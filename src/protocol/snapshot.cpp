#include "protocol/snapshot.hpp"

#include "util/bytes.hpp"

namespace protocol {

namespace {

void write(util::ByteWriter& out, sim::Vec2 v) {
    out.i32(v.x);
    out.i32(v.y);
}

sim::Vec2 read_vec2(util::ByteReader& in) {
    sim::Vec2 v;
    v.x = in.i32();
    v.y = in.i32();
    return v;
}

}  // namespace

// Layout: u8 weapon, u8 arena, u32 tick, u16 round, then for each player:
// position, facing (2 bytes), cooldown, score, one bit per bullet slot in use,
// and those bullets. 36 to 292 bytes.
std::vector<std::uint8_t> encode(const sim::State& state) {
    static_assert(sim::kMaxBulletsPerPlayer <= 8, "the slots must fit in one byte");

    util::ByteWriter out;
    out.u8(static_cast<std::uint8_t>(state.rules.weapon));
    out.u8(static_cast<std::uint8_t>(state.rules.arena));
    out.u32(state.tick);
    out.u16(state.round);
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        const sim::Player& player = state.players[i];
        write(out, player.position);
        // -1, 0 or 1 is sent as 0, 1 or 2.
        out.u8(static_cast<std::uint8_t>(player.facing.x + 1));
        out.u8(static_cast<std::uint8_t>(player.facing.y + 1));
        out.u8(player.cooldown);
        out.u16(player.score);

        unsigned used = 0;
        for (int slot = 0; slot < sim::kMaxBulletsPerPlayer; ++slot) {
            used |= state.bullets[i][slot].active ? 1U << slot : 0U;
        }
        out.u8(static_cast<std::uint8_t>(used));
        for (const sim::Bullet& bullet : state.bullets[i]) {
            if (bullet.active) {
                write(out, bullet.position);
                write(out, bullet.velocity);
            }
        }
    }
    return out.bytes();
}

std::optional<sim::State> decode(std::span<const std::uint8_t> bytes) {
    util::ByteReader in(bytes);
    sim::State state;
    const std::uint8_t weapon = in.u8();
    const std::uint8_t arena = in.u8();
    if (weapon >= sim::kWeaponCount || arena >= sim::kArenaCount) {
        return std::nullopt;
    }
    state.rules = {static_cast<sim::Weapon>(weapon), static_cast<sim::Arena>(arena)};
    state.tick = in.u32();
    state.round = in.u16();
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        sim::Player& player = state.players[i];
        player.position = read_vec2(in);
        player.facing.x = in.u8() - 1;
        player.facing.y = in.u8() - 1;
        if (player.facing.x > 1 || player.facing.y > 1) {
            return std::nullopt;
        }
        player.cooldown = in.u8();
        player.score = in.u16();

        const unsigned used = in.u8();
        for (int slot = 0; slot < sim::kMaxBulletsPerPlayer; ++slot) {
            if ((used >> slot & 1U) != 0) {
                sim::Bullet& bullet = state.bullets[i][slot];
                bullet.position = read_vec2(in);
                bullet.velocity = read_vec2(in);
                bullet.active = true;
            }
        }
    }
    if (!in.complete()) {
        return std::nullopt;
    }
    return state;
}

}  // namespace protocol
