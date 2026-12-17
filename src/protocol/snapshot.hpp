#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "sim/sim.hpp"

namespace protocol {

// A whole game state as bytes. Free bullet slots are not sent.
[[nodiscard]] std::vector<std::uint8_t> encode(const sim::State& state);

// Returns nothing if the bytes are not a valid state.
[[nodiscard]] std::optional<sim::State> decode(std::span<const std::uint8_t> bytes);

}  // namespace protocol
