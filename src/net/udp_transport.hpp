#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "net/transport.hpp"

namespace net {

// An IPv4 address and port, both in host order.
struct Address {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;

    bool operator==(const Address&) const = default;
};

// Reads "a.b.c.d:port". Returns nothing if the text is anything else.
[[nodiscard]] std::optional<Address> parse_address(std::string_view text);
[[nodiscard]] std::string to_string(Address address);

// The largest packet sent or received. The game's are under 300 bytes; staying
// far below the usual 1,500 byte link size keeps packets from being split.
inline constexpr std::size_t kMaxPacketSize = 1200;

struct UdpStats {
    int sent = 0;
    std::int64_t bytes_sent = 0;  // What the system took, without headers.
    int received = 0;
    // Packets dropped on receipt: from another address than the remote one,
    // or too large.
    int ignored = 0;
    // Sends the system refused, and "port unreachable" reports: Windows gives
    // one on receive after sending to a port no program listens to yet.
    int errors = 0;
};

// A real UDP socket, Windows only (Winsock). Sends to one remote address and
// keeps only what comes from it. Never waits: receive() returns at once.
class UdpTransport final : public Transport {
public:
    // Binds to `local` and sends to `remote`. Binding to 127.0.0.1 keeps the
    // socket off the network, and Windows' firewall does not ask about it.
    // Returns nothing and fills `error` if the socket cannot be opened.
    static std::unique_ptr<UdpTransport> open(Address local, Address remote, std::string& error);

    ~UdpTransport() override;
    UdpTransport(const UdpTransport&) = delete;
    UdpTransport& operator=(const UdpTransport&) = delete;

    void send(std::span<const std::uint8_t> bytes) override;
    [[nodiscard]] std::optional<Packet> receive() override;

    [[nodiscard]] const UdpStats& stats() const { return stats_; }

private:
    UdpTransport(std::uintptr_t socket, Address remote) : socket_(socket), remote_(remote) {}

    std::uintptr_t socket_;  // A Winsock SOCKET, kept out of this header.
    Address remote_;
    UdpStats stats_;
};

}  // namespace net
