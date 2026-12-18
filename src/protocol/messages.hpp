#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "sim/sim.hpp"

namespace protocol {

// How many of its latest inputs a client puts in every packet. An input is
// lost only if 8 packets in a row are: at 5% independent loss, about once in
// 10^10 packets.
inline constexpr int kInputHistory = 8;

// Client to server: the keys held during the client's latest ticks.
struct InputMessage {
    std::uint32_t tick = 0;  // Of inputs[0]. Client ticks start at 1.
    std::uint8_t count = 1;  // 1 to kInputHistory, and never more than tick.
    // Newest first: inputs[i] was held at tick - i. Unused slots stay empty.
    std::array<sim::PlayerInput, kInputHistory> inputs{};

    bool operator==(const InputMessage&) const = default;
};

// Server to clients: the game; for each player the client tick of the newest
// input the server has played, so that a client knows which of its keys are in
// this state; and the inputs played to reach this state.
struct StateMessage {
    sim::State state;
    std::array<std::uint32_t, sim::kPlayerCount> input_ticks{};  // 0: none yet.
    sim::Inputs inputs{};

    bool operator==(const StateMessage&) const = default;
};

[[nodiscard]] std::vector<std::uint8_t> encode(const InputMessage& message);
[[nodiscard]] std::vector<std::uint8_t> encode(const StateMessage& message);

// Return nothing if the bytes are not a valid message of that kind.
[[nodiscard]] std::optional<InputMessage> decode_input(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<StateMessage> decode_state(std::span<const std::uint8_t> bytes);

}  // namespace protocol
