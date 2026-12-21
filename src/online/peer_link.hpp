#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "methods/rollback.hpp"
#include "methods/settings.hpp"
#include "net/impairment.hpp"
#include "net/udp_transport.hpp"
#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace online {

struct Config {
    int player = 0;
    net::Address local;
    net::Address remote;
    // Added on top of the real network, which on one machine has none.
    net::Conditions conditions;
    std::uint64_t seed = 1;  // Of the added bad luck.
    methods::Settings settings;
};

// Ports used on one machine when none are given: player N listens on 7000 + N.
[[nodiscard]] Config local_config(int player);

// What a player measures on their own screen.
struct LinkMetrics {
    int own_jumps = 0;
    int opponent_jumps = 0;
    std::vector<double> opponent_jump_sizes;
    // The game's packets given to the network (hellos aside), lost or not, as
    // methods::Session counts them.
    std::int64_t game_packets = 0;
    std::int64_t game_bytes = 0;
};

// One player of a rollback match over a real UDP socket. It has no clock: the
// caller gives the time, real or not, so the same code runs in a tool, in a
// window and in tests.
//
// First the two players find each other: each sends a hello every 100 ms
// until it hears the other, and answers every hello it gets, in case its own
// were lost. Then the match starts, one tick() per game tick.
class PeerLink {
public:
    static std::unique_ptr<PeerLink> open(const Config& config, std::string& error);

    // Call often, with the time since opening: passes on the packets the
    // added bad luck held until now, and reads the ones that arrived.
    void poll(net::Time now);

    [[nodiscard]] bool connected() const { return connected_; }
    // Why the other player was refused, if they were: other settings or
    // another version.
    [[nodiscard]] const std::optional<std::string>& refused() const { return refused_; }
    // When a packet last came from the other player.
    [[nodiscard]] net::Time last_heard() const { return last_heard_; }

    // One game tick, once connected: sends the keys, plays with what arrived.
    void tick(sim::PlayerInput pressed);

    [[nodiscard]] const methods::RollbackPeer& peer() const { return peer_; }
    [[nodiscard]] const LinkMetrics& metrics() const { return metrics_; }
    [[nodiscard]] const net::Stats& impairment_stats() const { return impaired_.stats(); }
    [[nodiscard]] const net::UdpStats& udp_stats() const { return udp_->stats(); }

private:
    PeerLink(const Config& config, std::unique_ptr<net::UdpTransport> udp);
    void measure();

    Config config_;
    std::unique_ptr<net::UdpTransport> udp_;
    net::ImpairedTransport impaired_;
    methods::RollbackPeer peer_;

    net::Time now_{0};
    net::Time last_heard_{0};
    std::optional<net::Time> last_hello_;
    bool connected_ = false;
    std::optional<std::string> refused_;
    std::vector<protocol::PeerMessage> received_;  // Since the last tick.

    methods::Screen last_screen_;
    LinkMetrics metrics_;
};

}  // namespace online
