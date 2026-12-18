#include "sim/sim.hpp"

#include <algorithm>

namespace sim {

namespace {

// A bullet must not jump over a player between two ticks, even when they move
// towards each other.
static_assert(kBulletSpeed + kPlayerSpeed < kPlayerRadius + kBulletRadius);

// Each axis is -1, 0 or 1. Opposite buttons cancel out.
Vec2 direction(PlayerInput input) {
    const auto held = [input](Button button) { return (input.buttons & button) != 0 ? 1 : 0; };
    return {held(kRight) - held(kLeft), held(kDown) - held(kUp)};
}

Vec2 velocity(Vec2 direction, std::int32_t straight, std::int32_t diagonal) {
    const std::int32_t speed = (direction.x != 0 && direction.y != 0) ? diagonal : straight;
    return {direction.x * speed, direction.y * speed};
}

void move_player(Player& player, PlayerInput input) {
    const Vec2 wanted = direction(input);
    if (wanted == Vec2{}) {
        return;
    }
    player.facing = wanted;
    const Vec2 v = velocity(wanted, kPlayerSpeed, kPlayerSpeedDiagonal);
    player.position.x =
        std::clamp(player.position.x + v.x, kPlayerRadius, kArenaWidth - kPlayerRadius);
    player.position.y =
        std::clamp(player.position.y + v.y, kPlayerRadius, kArenaHeight - kPlayerRadius);
}

void move_bullets(Bullets& bullets) {
    for (Bullet& bullet : bullets) {
        if (!bullet.active) {
            continue;
        }
        bullet.position.x += bullet.velocity.x;
        bullet.position.y += bullet.velocity.y;
        const bool inside = bullet.position.x >= 0 && bullet.position.x <= kArenaWidth &&
                            bullet.position.y >= 0 && bullet.position.y <= kArenaHeight;
        if (!inside) {
            bullet = Bullet{};
        }
    }
}

void fire(Player& player, PlayerInput input, Bullets& bullets) {
    if (player.cooldown > 0) {
        --player.cooldown;
    }
    if ((input.buttons & kFire) == 0 || player.cooldown > 0) {
        return;
    }
    const auto slot = std::ranges::find(bullets, false, &Bullet::active);
    if (slot == bullets.end()) {
        return;
    }
    *slot = Bullet{.position = player.position,
                   .velocity = velocity(player.facing, kBulletSpeed, kBulletSpeedDiagonal),
                   .active = true};
    player.cooldown = kFireCooldownTicks;
}

bool touches(const Bullet& bullet, const Player& player) {
    // 64 bits: a squared distance in units overflows 32 bits.
    const std::int64_t dx = bullet.position.x - player.position.x;
    const std::int64_t dy = bullet.position.y - player.position.y;
    const std::int64_t reach = kPlayerRadius + kBulletRadius;
    return dx * dx + dy * dy <= reach * reach;
}

bool any_hit(const Bullets& bullets, const Player& target) {
    return std::ranges::any_of(bullets, [&target](const Bullet& bullet) {
        return bullet.active && touches(bullet, target);
    });
}

// FNV-1a, 64 bits: simple, fast enough, and sensitive to every byte.
class Fnv1a {
public:
    // Always the same 4 bytes in the same order, whatever the machine.
    void add(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            value_ ^= (value >> shift) & 0xFFU;
            value_ *= 0x100000001B3U;
        }
    }

    void add(Vec2 v) {
        add(static_cast<std::uint32_t>(v.x));
        add(static_cast<std::uint32_t>(v.y));
    }

    [[nodiscard]] std::uint64_t value() const { return value_; }

private:
    std::uint64_t value_ = 0xCBF29CE484222325U;
};

}  // namespace

State initial_state(Rules rules) {
    State state;
    state.rules = rules;
    state.players[0].position = {kArenaWidth / 4, kArenaHeight / 2};
    state.players[0].facing = {1, 0};
    state.players[1].position = {3 * kArenaWidth / 4, kArenaHeight / 2};
    state.players[1].facing = {-1, 0};
    return state;
}

State step(const State& state, const Inputs& inputs) {
    State next = state;
    ++next.tick;

    // Every phase runs for both players before the next one starts, so that the
    // processing order gives neither of them an advantage.
    for (int i = 0; i < kPlayerCount; ++i) {
        move_player(next.players[i], inputs[i]);
    }
    for (Bullets& bullets : next.bullets) {
        move_bullets(bullets);
    }
    for (int i = 0; i < kPlayerCount; ++i) {
        fire(next.players[i], inputs[i], next.bullets[i]);
    }

    const bool first_hits = any_hit(next.bullets[0], next.players[1]);
    const bool second_hits = any_hit(next.bullets[1], next.players[0]);
    if (first_hits || second_hits) {
        State round = initial_state(next.rules);
        round.tick = next.tick;
        round.players[0].score =
            static_cast<std::uint16_t>(next.players[0].score + (first_hits ? 1 : 0));
        round.players[1].score =
            static_cast<std::uint16_t>(next.players[1].score + (second_hits ? 1 : 0));
        return round;
    }
    return next;
}

std::uint64_t hash_state(const State& state) {
    // Field by field, never the raw memory: the compiler leaves padding bytes
    // between fields, and their content is not part of the game.
    //
    // The bindings list every field on purpose. Adding one to a struct breaks
    // the build here, so no field can be forgotten.
    Fnv1a hash;
    const auto& [rules, tick, players, all_bullets] = state;
    const auto& [weapon, arena] = rules;
    hash.add(static_cast<std::uint32_t>(weapon));
    hash.add(static_cast<std::uint32_t>(arena));
    hash.add(tick);
    for (const Player& player : players) {
        const auto& [position, facing, cooldown, score] = player;
        hash.add(position);
        hash.add(facing);
        hash.add(cooldown);
        hash.add(score);
    }
    for (const Bullets& bullets : all_bullets) {
        for (const Bullet& bullet : bullets) {
            const auto& [position, velocity, active] = bullet;
            hash.add(position);
            hash.add(velocity);
            hash.add(active ? 1U : 0U);
        }
    }
    return hash.value();
}

}  // namespace sim
