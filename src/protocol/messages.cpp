#include "protocol/messages.hpp"

#include "protocol/snapshot.hpp"
#include "util/bytes.hpp"

namespace protocol {

namespace {

// First byte of every packet, so that a packet of the wrong kind is refused.
enum Kind : std::uint8_t {
    kInput = 1,
    kState = 2,
};

constexpr std::uint8_t kAllButtons = sim::kUp | sim::kDown | sim::kLeft | sim::kRight | sim::kFire;

}  // namespace

// Layout: kind, u32 tick, u8 count, then count buttons bytes, newest first.
// 7 to 14 bytes.
std::vector<std::uint8_t> encode(const InputMessage& message) {
    util::ByteWriter out;
    out.u8(kInput);
    out.u32(message.tick);
    out.u8(message.count);
    for (int i = 0; i < message.count; ++i) {
        out.u8(message.inputs[i].buttons);
    }
    return out.bytes();
}

// Layout: kind, u32 input tick per player, buttons per player, then the state
// as snapshot.hpp writes it. 43 to 299 bytes.
std::vector<std::uint8_t> encode(const StateMessage& message) {
    util::ByteWriter out;
    out.u8(kState);
    for (const std::uint32_t tick : message.input_ticks) {
        out.u32(tick);
    }
    for (const sim::PlayerInput input : message.inputs) {
        out.u8(input.buttons);
    }
    std::vector<std::uint8_t> bytes = out.bytes();
    const std::vector<std::uint8_t> state = encode(message.state);
    bytes.insert(bytes.end(), state.begin(), state.end());
    return bytes;
}

std::optional<InputMessage> decode_input(std::span<const std::uint8_t> bytes) {
    util::ByteReader in(bytes);
    if (in.u8() != kInput) {
        return std::nullopt;
    }
    InputMessage message;
    message.tick = in.u32();
    message.count = in.u8();
    if (message.count < 1 || message.count > kInputHistory || message.count > message.tick) {
        return std::nullopt;
    }
    for (int i = 0; i < message.count; ++i) {
        message.inputs[i].buttons = in.u8();
        if ((message.inputs[i].buttons & ~kAllButtons) != 0) {
            return std::nullopt;
        }
    }
    if (!in.complete()) {
        return std::nullopt;
    }
    return message;
}

std::optional<StateMessage> decode_state(std::span<const std::uint8_t> bytes) {
    util::ByteReader in(bytes);
    if (in.u8() != kState) {
        return std::nullopt;
    }
    StateMessage message;
    for (std::uint32_t& tick : message.input_ticks) {
        tick = in.u32();
    }
    for (sim::PlayerInput& input : message.inputs) {
        input.buttons = in.u8();
        if ((input.buttons & ~kAllButtons) != 0) {
            return std::nullopt;
        }
    }
    if (in.remaining() == 0) {  // Also true when the header was cut short.
        return std::nullopt;
    }
    const auto state = decode(bytes.last(in.remaining()));
    if (!state) {
        return std::nullopt;
    }
    message.state = *state;
    return message;
}

}  // namespace protocol
