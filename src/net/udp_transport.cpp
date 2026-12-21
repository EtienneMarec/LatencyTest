#include "net/udp_transport.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <array>
#include <charconv>

namespace net {

namespace {

// Winsock must be started once per process before any socket is made.
bool start_winsock() {
    static const bool started = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
}

sockaddr_in to_sockaddr(Address address) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_addr.s_addr = htonl(address.ip);
    result.sin_port = htons(address.port);
    return result;
}

std::string last_error(const std::string& what) {
    return what + " failed, Winsock error " + std::to_string(WSAGetLastError());
}

}  // namespace

std::optional<Address> parse_address(std::string_view text) {
    Address address;
    const char* at = text.data();
    const char* const end = text.data() + text.size();
    for (int part = 0; part < 4; ++part) {
        unsigned value = 0;
        const auto [next, error] = std::from_chars(at, end, value);
        if (error != std::errc{} || next == at || value > 255) {
            return std::nullopt;
        }
        address.ip = (address.ip << 8U) | value;
        at = next;
        const char separator = part < 3 ? '.' : ':';
        if (at == end || *at != separator) {
            return std::nullopt;
        }
        ++at;
    }
    unsigned port = 0;
    const auto [next, error] = std::from_chars(at, end, port);
    if (error != std::errc{} || next != end || next == at || port == 0 || port > 65535) {
        return std::nullopt;
    }
    address.port = static_cast<std::uint16_t>(port);
    return address;
}

std::string to_string(Address address) {
    return std::to_string(address.ip >> 24U) + "." + std::to_string((address.ip >> 16U) & 0xFFU) +
           "." + std::to_string((address.ip >> 8U) & 0xFFU) + "." +
           std::to_string(address.ip & 0xFFU) + ":" + std::to_string(address.port);
}

std::unique_ptr<UdpTransport> UdpTransport::open(Address local, Address remote, std::string& error) {
    if (!start_winsock()) {
        error = "WSAStartup failed";
        return nullptr;
    }
    const SOCKET handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == INVALID_SOCKET) {
        error = last_error("socket");
        return nullptr;
    }
    u_long non_blocking = 1;
    const sockaddr_in bound = to_sockaddr(local);
    if (::ioctlsocket(handle, FIONBIO, &non_blocking) != 0) {
        error = last_error("ioctlsocket");
    } else if (::bind(handle, reinterpret_cast<const sockaddr*>(&bound), sizeof(bound)) != 0) {
        error = last_error("bind to " + to_string(local));
    } else {
        return std::unique_ptr<UdpTransport>(new UdpTransport(handle, remote));
    }
    ::closesocket(handle);
    return nullptr;
}

UdpTransport::~UdpTransport() {
    ::closesocket(static_cast<SOCKET>(socket_));
}

void UdpTransport::send(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > kMaxPacketSize) {
        ++stats_.errors;
        return;
    }
    const sockaddr_in to = to_sockaddr(remote_);
    const int sent = ::sendto(static_cast<SOCKET>(socket_), reinterpret_cast<const char*>(bytes.data()),
                              static_cast<int>(bytes.size()), 0, reinterpret_cast<const sockaddr*>(&to),
                              sizeof(to));
    if (sent == SOCKET_ERROR) {
        ++stats_.errors;  // Full send buffer or no route: UDP may drop, so may we.
        return;
    }
    ++stats_.sent;
    stats_.bytes_sent += sent;
}

std::optional<Packet> UdpTransport::receive() {
    std::array<char, kMaxPacketSize + 1> buffer{};
    for (;;) {
        sockaddr_in from{};
        int from_size = sizeof(from);
        const int size = ::recvfrom(static_cast<SOCKET>(socket_), buffer.data(),
                                    static_cast<int>(buffer.size()), 0,
                                    reinterpret_cast<sockaddr*>(&from), &from_size);
        if (size == SOCKET_ERROR) {
            const int code = WSAGetLastError();
            if (code == WSAECONNRESET || code == WSAEMSGSIZE) {
                // A "port unreachable" report about an earlier send, or a
                // packet too large: neither ends the connection.
                ++(code == WSAECONNRESET ? stats_.errors : stats_.ignored);
                continue;
            }
            return std::nullopt;  // WSAEWOULDBLOCK: nothing has arrived.
        }
        const Address sender{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)};
        if (sender != remote_ || static_cast<std::size_t>(size) > kMaxPacketSize) {
            ++stats_.ignored;
            continue;
        }
        ++stats_.received;
        return Packet(buffer.begin(), buffer.begin() + size);
    }
}

}  // namespace net
