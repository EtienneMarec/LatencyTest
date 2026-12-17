#pragma once

#include <array>
#include <cstdint>

#include "sim/sim.hpp"
#include "util/random.hpp"

namespace bots {

// Plays both seats from a seed, without looking at the game. Buttons are held
// for 8 to 30 ticks: changing them at every tick would look like no human, and
// would make guessing the opponent's inputs artificially hard later on.
class RandomInputs {
public:
    explicit RandomInputs(std::uint64_t seed) : random_(seed) {}

    sim::Inputs next();

private:
    struct Held {
        sim::PlayerInput input;
        int ticks_left = 0;
    };

    util::Random random_;
    std::array<Held, sim::kPlayerCount> held_;
};

}  // namespace bots
