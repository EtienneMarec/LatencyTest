#include "sim/sim.hpp"

#include <algorithm>

namespace sim {

namespace {

// A bullet must not jump over a player between two ticks, even when they move
// towards each other.
static_assert(kBulletSpeed + kPlayerSpeed < kPlayerRadius + kBulletRadius);

constexpr std::int32_t px(std::int32_t pixels) { return pixels * kUnitsPerPixel; }

constexpr Rect rect(std::int32_t left, std::int32_t top, std::int32_t right, std::int32_t bottom) {
    return {px(left), px(top), px(right), px(bottom)};
}

// The arena is 960 x 540 pixels. kWalls is the same seen in a mirror, so that
// neither seat has an advantage; kPeek and kCrossing are not, and the players
// swap roles every round instead.
constexpr std::array kWallsLayout{
    rect(450, 200, 510, 340),                            // Centre pillar.
    rect(220, 80, 260, 200), rect(220, 340, 260, 460),   // Left pair.
    rect(700, 80, 740, 200), rect(700, 340, 740, 460),   // Right pair.
};
// A thin wall hanging from the top: the mover starts behind it and walks down
// past its end, into the view of the holder, who waits far to the right.
constexpr std::array kPeekLayout{rect(500, 0, 540, 250)};
// Two covers with an open lane between them: the mover runs from one to the
// other, across the view of the holder, who waits far to the right.
constexpr std::array kCrossingLayout{rect(300, 60, 380, 250), rect(300, 340, 380, 540)};

struct Spawn {
    Vec2 position;
    Vec2 facing;
};

// Where each role starts a round: [0] the mover, [1] the holder.
constexpr std::array<Spawn, 2> kPeekSpawns{{{{px(480), px(180)}, {0, 1}},
                                            {{px(860), px(400)}, {-1, 0}}}};
constexpr std::array<Spawn, 2> kCrossingSpawns{{{{px(280), px(150)}, {0, 1}},
                                                {{px(860), px(295)}, {-1, 0}}}};
// kOpen and kWalls: [0] player 0, [1] player 1.
constexpr std::array<Spawn, 2> kSideSpawns{{{{kArenaWidth / 4, kArenaHeight / 2}, {1, 0}},
                                            {{3 * kArenaWidth / 4, kArenaHeight / 2}, {-1, 0}}}};

Spawn spawn(Arena arena, std::uint16_t round, int player) {
    switch (arena) {
        case Arena::kOpen:
        case Arena::kWalls:
            return kSideSpawns[player];
        case Arena::kPeek:
            return kPeekSpawns[player == mover(arena, round) ? 0 : 1];
        case Arena::kCrossing:
            return kCrossingSpawns[player == mover(arena, round) ? 0 : 1];
    }
    return kSideSpawns[player];
}

// Each axis is -1, 0 or 1. Opposite buttons cancel out.
Vec2 direction(PlayerInput input) {
    const auto held = [input](Button button) { return (input.buttons & button) != 0 ? 1 : 0; };
    return {held(kRight) - held(kLeft), held(kDown) - held(kUp)};
}

Vec2 velocity(Vec2 direction, std::int32_t straight, std::int32_t diagonal) {
    const std::int32_t speed = (direction.x != 0 && direction.y != 0) ? diagonal : straight;
    return {direction.x * speed, direction.y * speed};
}

// Each axis moves on its own, and is undone if it would enter a wall: along a
// wall, the other axis still moves, so the player slides. A player stops up to
// one step short of a wall, never inside.
void move_player(Player& player, PlayerInput input, Arena arena) {
    const Vec2 wanted = direction(input);
    if (wanted == Vec2{}) {
        return;
    }
    player.facing = wanted;
    const Vec2 v = velocity(wanted, kPlayerSpeed, kPlayerSpeedDiagonal);
    const Vec2 start = player.position;
    player.position.x =
        std::clamp(player.position.x + v.x, kPlayerRadius, kArenaWidth - kPlayerRadius);
    if (overlaps_wall(player.position, kPlayerRadius, arena)) {
        player.position.x = start.x;
    }
    player.position.y =
        std::clamp(player.position.y + v.y, kPlayerRadius, kArenaHeight - kPlayerRadius);
    if (overlaps_wall(player.position, kPlayerRadius, arena)) {
        player.position.y = start.y;
    }
}

// A bullet moves 8 pixels a tick and every wall is at least 40 thick: none
// can jump over one.
void move_bullets(Bullets& bullets, Arena arena) {
    for (Bullet& bullet : bullets) {
        if (!bullet.active) {
            continue;
        }
        bullet.position.x += bullet.velocity.x;
        bullet.position.y += bullet.velocity.y;
        const bool inside = bullet.position.x >= 0 && bullet.position.x <= kArenaWidth &&
                            bullet.position.y >= 0 && bullet.position.y <= kArenaHeight;
        if (!inside || overlaps_wall(bullet.position, kBulletRadius, arena)) {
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

std::span<const Rect> walls(Arena arena) {
    switch (arena) {
        case Arena::kOpen:
            return {};
        case Arena::kWalls:
            return kWallsLayout;
        case Arena::kPeek:
            return kPeekLayout;
        case Arena::kCrossing:
            return kCrossingLayout;
    }
    return {};
}

bool overlaps_wall(Vec2 center, std::int32_t radius, Arena arena) {
    for (const Rect& wall : walls(arena)) {
        // The point of the wall closest to the centre. 64 bits: a squared
        // distance in units overflows 32 bits.
        const std::int64_t dx = center.x - std::clamp(center.x, wall.left, wall.right);
        const std::int64_t dy = center.y - std::clamp(center.y, wall.top, wall.bottom);
        if (dx * dx + dy * dy < std::int64_t{radius} * radius) {
            return true;
        }
    }
    return false;
}

int mover(Arena arena, std::uint16_t round) {
    const bool roles = arena == Arena::kPeek || arena == Arena::kCrossing;
    return roles ? round % 2 : 0;
}

State start_round(Rules rules, std::uint16_t round) {
    State state;
    state.rules = rules;
    state.round = round;
    for (int i = 0; i < kPlayerCount; ++i) {
        const Spawn start = spawn(rules.arena, round, i);
        state.players[i].position = start.position;
        state.players[i].facing = start.facing;
    }
    return state;
}

State initial_state(Rules rules) { return start_round(rules, 0); }

State step(const State& state, const Inputs& inputs) {
    State next = state;
    ++next.tick;

    // Every phase runs for both players before the next one starts, so that the
    // processing order gives neither of them an advantage.
    for (int i = 0; i < kPlayerCount; ++i) {
        move_player(next.players[i], inputs[i], next.rules.arena);
    }
    for (Bullets& bullets : next.bullets) {
        move_bullets(bullets, next.rules.arena);
    }
    for (int i = 0; i < kPlayerCount; ++i) {
        fire(next.players[i], inputs[i], next.bullets[i]);
    }

    const bool first_hits = any_hit(next.bullets[0], next.players[1]);
    const bool second_hits = any_hit(next.bullets[1], next.players[0]);
    if (first_hits || second_hits) {
        State round = start_round(next.rules, static_cast<std::uint16_t>(next.round + 1));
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
    const auto& [rules, tick, round, players, all_bullets] = state;
    const auto& [weapon, arena] = rules;
    hash.add(static_cast<std::uint32_t>(weapon));
    hash.add(static_cast<std::uint32_t>(arena));
    hash.add(tick);
    hash.add(round);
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
