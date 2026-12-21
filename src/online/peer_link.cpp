#include "online/peer_link.hpp"

#include <cmath>

#include "util/random.hpp"

namespace online {

namespace {

constexpr net::Time kHelloInterval{100'000};

double distance_in_pixels(sim::Vec2 a, sim::Vec2 b) {
    const double dx = static_cast<double>(a.x) - static_cast<double>(b.x);
    const double dy = static_cast<double>(a.y) - static_cast<double>(b.y);
    return std::sqrt(dx * dx + dy * dy) / sim::kUnitsPerPixel;
}

// The seed of the added bad luck on what this player sends: the same as the
// direction this player sends on in a simulated network with that seed.
std::uint64_t direction_seed(std::uint64_t seed, int player) {
    util::Random seeds(seed);
    const std::uint64_t first = seeds.next();
    return player == 0 ? first : seeds.next();
}

}  // namespace

Config local_config(int player) {
    constexpr std::uint32_t kLoopback = 0x7F000001;
    Config config;
    config.player = player;
    config.local = {kLoopback, static_cast<std::uint16_t>(7000 + player)};
    config.remote = {kLoopback, static_cast<std::uint16_t>(7000 + (1 - player))};
    config.conditions = net::kTargetConditions;
    config.settings.method = methods::Method::kRollback;
    return config;
}

std::unique_ptr<PeerLink> PeerLink::open(const Config& config, std::string& error) {
    auto udp = net::UdpTransport::open(config.local, config.remote, error);
    if (!udp) {
        return nullptr;
    }
    return std::unique_ptr<PeerLink>(new PeerLink(config, std::move(udp)));
}

PeerLink::PeerLink(const Config& config, std::unique_ptr<net::UdpTransport> udp)
    : config_(config),
      udp_(std::move(udp)),
      impaired_(*udp_, config.conditions, direction_seed(config.seed, config.player)),
      peer_(config.player, config.settings) {}

void PeerLink::poll(net::Time now) {
    now_ = now;
    impaired_.advance_to(now_);
    const protocol::HelloMessage hello{
        .input_delay_ticks = static_cast<std::uint8_t>(config_.settings.input_delay_ticks),
        .rules = config_.settings.rules};
    while (const auto packet = impaired_.receive()) {
        if (const auto message = protocol::decode_peer(*packet)) {
            received_.push_back(*message);
            connected_ = true;
        } else if (const auto other = protocol::decode_hello(*packet)) {
            if (other->rules != hello.rules) {
                refused_ = "the other player plays another weapon or arena";
                continue;
            }
            if (*other != hello) {
                refused_ = "the other player plays with an input delay of " +
                           std::to_string(other->input_delay_ticks) + " ticks";
                continue;
            }
            connected_ = true;
            impaired_.send(protocol::encode(hello));  // They may not have heard ours.
        } else {
            continue;  // Not a game packet: neither proof of life nor news.
        }
        last_heard_ = now_;
    }
    if (!connected_ && (!last_hello_ || now_ - *last_hello_ >= kHelloInterval)) {
        last_hello_ = now_;
        impaired_.send(protocol::encode(hello));
    }
}

void PeerLink::tick(sim::PlayerInput pressed) {
    if (const auto message = peer_.begin_tick(pressed)) {
        const std::vector<std::uint8_t> bytes = protocol::encode(*message);
        ++metrics_.game_packets;
        metrics_.game_bytes += static_cast<std::int64_t>(bytes.size());
        impaired_.send(bytes);
    }
    peer_.end_tick(received_);
    received_.clear();
    measure();
}

// As methods::Session measures jumps: a circle moving more than twice its
// speed in one tick, a new round aside.
void PeerLink::measure() {
    const methods::Screen& now = peer_.screen();
    for (int shown = 0; shown < sim::kPlayerCount; ++shown) {
        const double moved = distance_in_pixels(last_screen_.state.players[shown].position,
                                                now.state.players[shown].position);
        const double limit = 2.0 * sim::kPlayerSpeed / sim::kUnitsPerPixel;
        if (moved > limit && now.rounds[shown] <= last_screen_.rounds[shown]) {
            if (shown == config_.player) {
                ++metrics_.own_jumps;
            } else {
                ++metrics_.opponent_jumps;
                metrics_.opponent_jump_sizes.push_back(moved);
            }
        }
    }
    last_screen_ = now;
}

}  // namespace online
