#include <doctest/doctest.h>

#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "net/udp_transport.hpp"

namespace {

// Real sockets on this machine. Ports high enough to be free in practice.
const net::Address kA{0x7F000001, 47'301};  // 127.0.0.1
const net::Address kB{0x7F000001, 47'302};

// Loopback packets take microseconds, but not zero: retry for a while.
std::optional<net::Packet> wait_for(net::Transport& transport) {
    for (int i = 0; i < 200; ++i) {
        if (auto packet = transport.receive()) {
            return packet;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return std::nullopt;
}

}  // namespace

TEST_CASE("addresses are read and written as a.b.c.d:port") {
    CHECK(net::parse_address("127.0.0.1:7000") == net::Address{0x7F000001, 7000});
    CHECK(net::parse_address("192.168.1.20:65535") == net::Address{0xC0A80114, 65535});
    CHECK(net::to_string({0xC0A80114, 7001}) == "192.168.1.20:7001");
    for (const char* wrong : {"", "127.0.0.1", "127.0.0.1:", "127.0.0:7000", "256.0.0.1:7000",
                              "127.0.0.1:0", "127.0.0.1:65536", "127.0.0.1:70x", "localhost:7000",
                              "1.2.3.4.5:6"}) {
        CAPTURE(wrong);
        CHECK_FALSE(net::parse_address(wrong).has_value());
    }
}

TEST_CASE("two UDP sockets exchange packets whole") {
    std::string error;
    const auto a = net::UdpTransport::open(kA, kB, error);
    REQUIRE_MESSAGE(a != nullptr, error);
    const auto b = net::UdpTransport::open(kB, kA, error);
    REQUIRE_MESSAGE(b != nullptr, error);

    CHECK_FALSE(a->receive().has_value());  // Never waits.
    const std::vector<std::uint8_t> hello{1, 2, 3, 250};
    a->send(hello);
    CHECK(wait_for(*b) == hello);
    const std::vector<std::uint8_t> big(net::kMaxPacketSize, 7);
    b->send(big);
    CHECK(wait_for(*a) == big);
    CHECK(a->stats().sent == 1);
    CHECK(b->stats().received == 1);
}

TEST_CASE("a UDP socket refuses too large packets, and ignores strangers") {
    std::string error;
    const auto a = net::UdpTransport::open(kA, kB, error);
    REQUIRE_MESSAGE(a != nullptr, error);
    const auto b = net::UdpTransport::open(kB, kA, error);
    REQUIRE_MESSAGE(b != nullptr, error);
    const net::Address stranger_address{0x7F000001, 47'303};
    const auto stranger = net::UdpTransport::open(stranger_address, kB, error);
    REQUIRE_MESSAGE(stranger != nullptr, error);

    a->send(std::vector<std::uint8_t>(net::kMaxPacketSize + 1, 0));
    CHECK(a->stats().errors == 1);
    stranger->send(std::vector<std::uint8_t>{9});
    a->send(std::vector<std::uint8_t>{1});
    CHECK(wait_for(*b) == std::vector<std::uint8_t>{1});
    CHECK(b->stats().ignored == 1);
}

TEST_CASE("sending before the other side listens does not break the socket") {
    std::string error;
    const auto a = net::UdpTransport::open(kA, kB, error);
    REQUIRE_MESSAGE(a != nullptr, error);
    // Nobody on kB yet: Windows answers "port unreachable", reported on the
    // next receive as an error that must not stop it.
    a->send(std::vector<std::uint8_t>{1});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK_FALSE(a->receive().has_value());
    const auto b = net::UdpTransport::open(kB, kA, error);
    REQUIRE_MESSAGE(b != nullptr, error);
    b->send(std::vector<std::uint8_t>{2});
    CHECK(wait_for(*a) == std::vector<std::uint8_t>{2});
    MESSAGE("port unreachable reports seen: ", a->stats().errors);
}

TEST_CASE("a port already taken is reported") {
    std::string error;
    const auto a = net::UdpTransport::open(kA, kB, error);
    REQUIRE(a != nullptr);
    const auto again = net::UdpTransport::open(kA, kB, error);
    CHECK(again == nullptr);
    CHECK(error.find("bind to 127.0.0.1:47301 failed") == 0);
}
