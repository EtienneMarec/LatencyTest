#include "protocol/messages.hpp"

#include "protocol/snapshot.hpp"

namespace protocol {

namespace {

// First byte of every packet, so that a packet of the wrong kind is refused.
enum Kind : std::uint8_t {
    kInput = 1,
    kState = 2,
    kPeer = 3,
    kHello = 4,
};

// Changed whenever a message's layout changes, so that two different builds
// refuse to play together.
constexpr std::uint8_t kProtocolVersion = 6;

constexpr std::uint8_t kAllButtons = sim::kUp | sim::kDown | sim::kLeft | sim::kRight | sim::kFire;

}  // namespace

void write_input(util::ByteWriter& out, sim::PlayerInput input) {
    out.u8(input.buttons);
    out.u8(static_cast<std::uint8_t>(input.aim_x));
    out.u8(static_cast<std::uint8_t>(input.aim_y));
}

std::optional<sim::PlayerInput> read_input(util::ByteReader& in) {
    sim::PlayerInput input;
    input.buttons = in.u8();
    input.aim_x = static_cast<std::int8_t>(in.u8());
    input.aim_y = static_cast<std::int8_t>(in.u8());
    if ((input.buttons & ~kAllButtons) != 0 || input.aim_x < -sim::kMaxAim ||
        input.aim_y < -sim::kMaxAim) {
        return std::nullopt;
    }
    return input;
}

// Layout: kind, u32 tick, u8 count, u32 server tick, then count inputs, newest
// first, each followed by its u32 view tick, and, if it fires, a u8 claim
// (1: hit) and for a hit the i32 x and y of the target. 17 to 138 bytes.
std::vector<std::uint8_t> encode(const InputMessage& message) {
    util::ByteWriter out;
    out.u8(kInput);
    out.u32(message.tick);
    out.u8(message.count);
    out.u32(message.server_tick);
    for (int i = 0; i < message.count; ++i) {
        write_input(out, message.inputs[i]);
        out.u32(message.view_ticks[i]);
        if ((message.inputs[i].buttons & sim::kFire) != 0) {
            const Claim& claim = message.claims[i];
            out.u8(claim.hit ? 1 : 0);
            if (claim.hit) {
                out.i32(claim.target.x);
                out.i32(claim.target.y);
            }
        }
    }
    return out.bytes();
}

// Layout: kind, u32 input tick per player, input per player, then the state
// as snapshot.hpp writes it. 53 to 329 bytes.
std::vector<std::uint8_t> encode(const StateMessage& message) {
    util::ByteWriter out;
    out.u8(kState);
    for (const std::uint32_t tick : message.input_ticks) {
        out.u32(tick);
    }
    for (const sim::PlayerInput input : message.inputs) {
        write_input(out, input);
    }
    std::vector<std::uint8_t> bytes = out.bytes();
    const std::vector<std::uint8_t> state = encode(message.state);
    bytes.insert(bytes.end(), state.begin(), state.end());
    return bytes;
}

// Layout: kind, u32 tick, u8 count, count inputs newest first, i8 advantage,
// u32 hash tick, u64 hash, u32 ack, u8 resend count, then if it is not 0:
// u32 resend tick and the inputs sent again, oldest first. 27 to 148 bytes.
std::vector<std::uint8_t> encode(const PeerMessage& message) {
    util::ByteWriter out;
    out.u8(kPeer);
    out.u32(message.tick);
    out.u8(message.count);
    for (int i = 0; i < message.count; ++i) {
        write_input(out, message.inputs[i]);
    }
    out.u8(static_cast<std::uint8_t>(message.advantage));
    out.u32(message.hash_tick);
    out.u64(message.hash);
    out.u32(message.ack);
    out.u8(message.resend_count);
    if (message.resend_count > 0) {
        out.u32(message.resend_tick);
        for (int i = 0; i < message.resend_count; ++i) {
            write_input(out, message.resent[i]);
        }
    }
    return out.bytes();
}

// Layout: kind, u8 protocol version, u8 input delay, u8 weapon, u8 arena.
// 5 bytes.
std::vector<std::uint8_t> encode(const HelloMessage& message) {
    util::ByteWriter out;
    out.u8(kHello);
    out.u8(kProtocolVersion);
    out.u8(message.input_delay_ticks);
    out.u8(static_cast<std::uint8_t>(message.rules.weapon));
    out.u8(static_cast<std::uint8_t>(message.rules.arena));
    return out.bytes();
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
    message.server_tick = in.u32();
    for (int i = 0; i < message.count; ++i) {
        const auto input = read_input(in);
        if (!input) {
            return std::nullopt;
        }
        message.inputs[i] = *input;
        message.view_ticks[i] = in.u32();
        if ((input->buttons & sim::kFire) != 0) {
            const std::uint8_t hit = in.u8();
            if (hit > 1) {
                return std::nullopt;
            }
            if (hit == 1) {
                message.claims[i].hit = true;
                message.claims[i].target.x = in.i32();
                message.claims[i].target.y = in.i32();
            }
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
        const auto read = read_input(in);
        if (!read) {
            return std::nullopt;
        }
        input = *read;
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

std::optional<PeerMessage> decode_peer(std::span<const std::uint8_t> bytes) {
    util::ByteReader in(bytes);
    if (in.u8() != kPeer) {
        return std::nullopt;
    }
    PeerMessage message;
    message.tick = in.u32();
    message.count = in.u8();
    if (message.count < 1 || message.count > kInputHistory || message.count > message.tick) {
        return std::nullopt;
    }
    for (int i = 0; i < message.count; ++i) {
        const auto input = read_input(in);
        if (!input) {
            return std::nullopt;
        }
        message.inputs[i] = *input;
    }
    message.advantage = static_cast<std::int8_t>(in.u8());
    message.hash_tick = in.u32();
    message.hash = in.u64();
    message.ack = in.u32();
    message.resend_count = in.u8();
    if (message.resend_count > kResendLimit) {
        return std::nullopt;
    }
    if (message.resend_count > 0) {
        message.resend_tick = in.u32();
        if (message.resend_tick < 1) {
            return std::nullopt;
        }
        for (int i = 0; i < message.resend_count; ++i) {
            const auto input = read_input(in);
            if (!input) {
                return std::nullopt;
            }
            message.resent[i] = *input;
        }
    }
    if (!in.complete()) {
        return std::nullopt;
    }
    return message;
}

std::optional<HelloMessage> decode_hello(std::span<const std::uint8_t> bytes) {
    util::ByteReader in(bytes);
    if (in.u8() != kHello || in.u8() != kProtocolVersion) {
        return std::nullopt;
    }
    HelloMessage message;
    message.input_delay_ticks = in.u8();
    const std::uint8_t weapon = in.u8();
    const std::uint8_t arena = in.u8();
    if (weapon >= sim::kWeaponCount || arena >= sim::kArenaCount) {
        return std::nullopt;
    }
    message.rules = {static_cast<sim::Weapon>(weapon), static_cast<sim::Arena>(arena)};
    if (!in.complete()) {
        return std::nullopt;
    }
    return message;
}

}  // namespace protocol
