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

// Layout: kind, u32 tick, buttons. 6 bytes.
std::vector<std::uint8_t> encode(const InputMessage& message) {
    util::ByteWriter out;
    out.u8(kInput);
    out.u32(message.tick);
    out.u8(message.input.buttons);
    return out.bytes();
}

// Layout: kind, u32 input tick per player, then the state as snapshot.hpp
// writes it. 41 to 297 bytes.
std::vector<std::uint8_t> encode(const StateMessage& message) {
    util::ByteWriter out;
    out.u8(kState);
    for (const std::uint32_t tick : message.input_ticks) {
        out.u32(tick);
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
    message.input.buttons = in.u8();
    if (!in.complete() || (message.input.buttons & ~kAllButtons) != 0) {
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
