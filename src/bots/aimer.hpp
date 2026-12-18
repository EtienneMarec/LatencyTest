#pragma once

#include <array>
#include <cstdint>

#include "sim/sim.hpp"
#include "util/random.hpp"

namespace bots {

// Plays both seats like a player who attacks: each one looks at their own
// screen, walks towards the opponent they see there and fires. Its keys
// depend on what the screen shows, so they change with the method and the
// network, as a human's would.
//
// Decisions are held for 6 to 20 ticks, a human's reaction time, and one in
// four is a random dodge without firing.
class Aimer {
public:
    explicit Aimer(std::uint64_t seed) : random_(seed) {}

    // screens[i] is what player i sees now.
    sim::Inputs next(const std::array<const sim::State*, sim::kPlayerCount>& screens);

private:
    struct Held {
        sim::PlayerInput input;
        int ticks_left = 0;
    };

    util::Random random_;
    std::array<Held, sim::kPlayerCount> held_;
};

}  // namespace bots
