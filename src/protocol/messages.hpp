#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "sim/sim.hpp"
#include "util/bytes.hpp"

namespace protocol {

// One input in 3 bytes: buttons, aim x, aim y. Used by every message and by
// recordings. Reading refuses unknown buttons and an aim of -128.
void write_input(util::ByteWriter& out, sim::PlayerInput input);
[[nodiscard]] std::optional<sim::PlayerInput> read_input(util::ByteReader& in);

// How many of its latest inputs a client puts in every packet. An input is
// lost only if 8 packets in a row are: at 5% independent loss, about once in
// 10^10 packets.
inline constexpr int kInputHistory = 8;

// The most older inputs a rollback peer sends again in one message.
inline constexpr int kResendLimit = 32;

// What a client's screen said of a shot: hit, and where the opponent was
// shown, or missed. Judged by the server only under HitRule::kClaim.
struct Claim {
    bool hit = false;
    sim::Vec2 target;  // Only for a hit.

    bool operator==(const Claim&) const = default;
};

// Client to server: the keys held during the client's latest ticks.
struct InputMessage {
    std::uint32_t tick = 0;  // Of inputs[0]. Client ticks start at 1.
    std::uint8_t count = 1;  // 1 to kInputHistory, and never more than tick.
    // The tick of the newest state the client has received, 0 before any.
    // The server measures the client's round trip from it.
    std::uint32_t server_tick = 0;
    // Newest first: inputs[i] was held at tick - i. Unused slots stay empty.
    std::array<sim::PlayerInput, kInputHistory> inputs{};
    // For each input, the server tick of the opponent on the screen it was
    // pressed on: what the player was looking at. 0 before any state.
    std::array<std::uint32_t, kInputHistory> view_ticks{};
    // For each input with the fire button, the client's verdict on its shot.
    // Not sent for the others, which keep an empty claim.
    std::array<Claim, kInputHistory> claims{};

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

// Peer to peer, for rollback: the sender's latest inputs, as in InputMessage,
// but counted in game ticks (the tick each input is played at, input delay
// included), plus what the two peers need to stay together.
struct PeerMessage {
    std::uint32_t tick = 0;  // Game tick of inputs[0]. Game ticks start at 1.
    std::uint8_t count = 1;  // 1 to kInputHistory, and never more than tick.
    // Newest first: inputs[i] is played at tick - i. Unused slots stay empty.
    std::array<sim::PlayerInput, kInputHistory> inputs{};
    // How many ticks the sender's inputs are ahead of the receiver's inputs it
    // has received. Each peer compares it with its own view to find out
    // whether it runs ahead of the other.
    std::int8_t advantage = 0;
    // Hash of the sender's state at hash_tick, a tick both peers' inputs are
    // known for. 0: none yet. Used to detect a desynchronization.
    std::uint32_t hash_tick = 0;
    std::uint64_t hash = 0;
    // The newest game tick up to which the sender has every input of the
    // receiver. The receiver sends again what lies between it and its newest
    // inputs: without it, a run of kInputHistory lost messages would lose
    // inputs for good.
    std::uint32_t ack = 0;
    // Older inputs sent again, oldest first: resent[i] is played at
    // resend_tick + i. None if resend_count is 0.
    std::uint32_t resend_tick = 0;
    std::uint8_t resend_count = 0;
    std::array<sim::PlayerInput, kResendLimit> resent{};

    bool operator==(const PeerMessage&) const = default;
};

// Peer to peer, before the match: "I am here, and these are my settings".
// Each peer sends it until it hears the other, and answers every one it gets.
// Both must play with the same input delay: the first ticks' empty inputs
// depend on it.
struct HelloMessage {
    std::uint8_t input_delay_ticks = 0;
    sim::Rules rules{};

    bool operator==(const HelloMessage&) const = default;
};

[[nodiscard]] std::vector<std::uint8_t> encode(const InputMessage& message);
[[nodiscard]] std::vector<std::uint8_t> encode(const StateMessage& message);
[[nodiscard]] std::vector<std::uint8_t> encode(const PeerMessage& message);
[[nodiscard]] std::vector<std::uint8_t> encode(const HelloMessage& message);

// Return nothing if the bytes are not a valid message of that kind.
[[nodiscard]] std::optional<InputMessage> decode_input(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<StateMessage> decode_state(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<PeerMessage> decode_peer(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<HelloMessage> decode_hello(std::span<const std::uint8_t> bytes);

}  // namespace protocol
