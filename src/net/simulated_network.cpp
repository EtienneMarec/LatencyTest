#include "net/simulated_network.hpp"

#include <algorithm>

namespace net {

namespace {

bool happens(util::Random& random, int percent) {
    return random.below(100) < percent;
}

// Uniform between -jitter and +jitter.
Time draw_jitter(util::Random& random, Time jitter) {
    return Time{random.below(static_cast<int>(2 * jitter.count() + 1))} - jitter;
}

}  // namespace

SimulatedNetwork::SimulatedNetwork(const Conditions& conditions, std::uint64_t seed)
    : SimulatedNetwork(conditions, util::Random(seed)) {}

// Each direction has its own generator, so that traffic one way never changes
// what is lost the other way.
SimulatedNetwork::SimulatedNetwork(const Conditions& conditions, util::Random seeds)
    : conditions_(conditions),
      directions_{Direction{util::Random(seeds.next()), {}, {}},
                  Direction{util::Random(seeds.next()), {}, {}}},
      endpoints_{Endpoint(*this, 0), Endpoint(*this, 1)} {}

void SimulatedNetwork::Endpoint::send(std::span<const std::uint8_t> bytes) {
    Direction& direction = network_.directions_[machine_];
    const Conditions& conditions = network_.conditions_;

    // Always five draws per packet, even when some are not used. The fate of
    // packet N then depends on the seed and N only: changing the latency, or
    // what happened to earlier packets, does not shift the luck of later ones.
    util::Random& random = direction.random;
    const bool is_lost = happens(random, conditions.loss_percent);
    const bool is_duplicated = happens(random, conditions.duplicate_percent);
    const bool is_held_back = happens(random, conditions.reorder_percent);
    const Time jitter = draw_jitter(random, conditions.jitter);
    const Time copy_jitter = draw_jitter(random, conditions.jitter);

    ++direction.stats.sent;
    if (is_lost) {
        ++direction.stats.lost;
        return;
    }

    const auto deliver_after = [&](Time delay) {
        direction.in_flight.emplace(network_.now_ + std::max(delay, Time{0}),
                                    Packet(bytes.begin(), bytes.end()));
    };
    direction.stats.held_back += is_held_back ? 1 : 0;
    deliver_after(conditions.latency + jitter + (is_held_back ? kReorderDelay : Time{0}));
    if (is_duplicated) {
        ++direction.stats.duplicated;
        deliver_after(conditions.latency + copy_jitter);
    }
}

std::optional<Packet> SimulatedNetwork::Endpoint::receive() {
    auto& in_flight = network_.directions_[1 - machine_].in_flight;
    const auto first = in_flight.begin();
    if (first == in_flight.end() || first->first > network_.now_) {
        return std::nullopt;
    }
    Packet packet = std::move(first->second);
    in_flight.erase(first);
    return packet;
}

}  // namespace net
