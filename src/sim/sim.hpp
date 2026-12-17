#pragma once

#include <array>
#include <cstdint>

namespace sim {

inline constexpr int kTicksPerSecond = 60;
inline constexpr int kPlayerCount = 2;

// Buttons held by one player during one tick, one bit per button.
struct PlayerInput {
    std::uint8_t buttons = 0;
};

using Inputs = std::array<PlayerInput, kPlayerCount>;

// Everything the game needs to compute the next tick.
struct State {
    std::uint32_t tick = 0;
};

// Returns the state one tick later. Same arguments, same result, always.
[[nodiscard]] State step(const State& state, const Inputs& inputs);

}  // namespace sim
