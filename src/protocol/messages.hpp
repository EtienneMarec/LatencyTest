#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "sim/sim.hpp"

namespace protocol {

// Client to server: the keys held during one tick of the client.
struct InputMessage {
    std::uint32_t tick = 0;  // Client ticks start at 1.
    sim::PlayerInput input;

    bool operator==(const InputMessage&) const = default;
};

// Server to clients: the game, and for each player the tick of the newest input
// the server has used, so that a client knows which of its keys are on screen.
struct StateMessage {
    sim::State state;
    std::array<std::uint32_t, sim::kPlayerCount> input_ticks{};  // 0: none yet.

    bool operator==(const StateMessage&) const = default;
};

[[nodiscard]] std::vector<std::uint8_t> encode(const InputMessage& message);
[[nodiscard]] std::vector<std::uint8_t> encode(const StateMessage& message);

// Return nothing if the bytes are not a valid message of that kind.
[[nodiscard]] std::optional<InputMessage> decode_input(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<StateMessage> decode_state(std::span<const std::uint8_t> bytes);

}  // namespace protocol
