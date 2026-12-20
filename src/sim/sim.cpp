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
    if (wanted == Vec2{} || player.cooldown > kFireCooldownTicks) {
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

void fire(Player& player, PlayerInput input, Weapon weapon, Bullets& bullets, Shot& shot) {
    if (player.cooldown > 0) {
        --player.cooldown;
    }
    if ((input.buttons & kFire) == 0 || player.cooldown > 0) {
        return;
    }
    if (weapon == Weapon::kHitscan) {
        shot = {.fired = true, .from = player.position, .aim = aim_of(player, input), .hit = false};
        player.cooldown = kFireCooldownTicks;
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

// The sign of the cross product (b - a) x (c - a): which side of the line ab
// the point c is on. Coordinates are below 2^19 units, so each product is
// below 2^39: no overflow in 64 bits.
int orientation(Vec2 a, Vec2 b, Vec2 c) {
    const std::int64_t cross = std::int64_t{b.x - a.x} * (c.y - a.y) -
                               std::int64_t{b.y - a.y} * (c.x - a.x);
    return (cross > 0) - (cross < 0);
}

// Whether c, known to be on the line ab, is within the segment's box.
bool within(Vec2 a, Vec2 b, Vec2 c) {
    return std::min(a.x, b.x) <= c.x && c.x <= std::max(a.x, b.x) && std::min(a.y, b.y) <= c.y &&
           c.y <= std::max(a.y, b.y);
}

bool segments_cross(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    const int o1 = orientation(a, b, c);
    const int o2 = orientation(a, b, d);
    const int o3 = orientation(c, d, a);
    const int o4 = orientation(c, d, b);
    if (o1 != o2 && o3 != o4) {
        return true;
    }
    return (o1 == 0 && within(a, b, c)) || (o2 == 0 && within(a, b, d)) ||
           (o3 == 0 && within(c, d, a)) || (o4 == 0 && within(c, d, b));
}

bool inside(Vec2 p, const Rect& wall) {
    return wall.left <= p.x && p.x <= wall.right && wall.top <= p.y && p.y <= wall.bottom;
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

Vec2 aim_of(const Player& player, PlayerInput input) {
    if (input.aim_x == 0 && input.aim_y == 0) {
        return {player.facing.x * kMaxAim, player.facing.y * kMaxAim};
    }
    return {input.aim_x, input.aim_y};
}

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
        if (rules.weapon == Weapon::kHitscan) {
            state.players[i].cooldown = kRoundStartCooldown;
        }
    }
    return state;
}

State initial_state(Rules rules) { return start_round(rules, 0); }

bool clear_line(Vec2 a, Vec2 b, Arena arena) {
    for (const Rect& wall : walls(arena)) {
        const Vec2 corners[] = {{wall.left, wall.top},
                                {wall.right, wall.top},
                                {wall.right, wall.bottom},
                                {wall.left, wall.bottom}};
        if (inside(a, wall) || inside(b, wall)) {
            return false;
        }
        for (int i = 0; i < 4; ++i) {
            if (segments_cross(a, b, corners[i], corners[(i + 1) % 4])) {
                return false;
            }
        }
    }
    return true;
}

namespace {

// The largest s with s * s <= value, for 0 <= value < 2^30.
std::int64_t integer_sqrt(std::int64_t value) {
    std::int64_t low = 0;
    std::int64_t high = std::int64_t{1} << 15;
    while (high - low > 1) {
        const std::int64_t middle = (low + high) / 2;
        (middle * middle <= value ? low : high) = middle;
    }
    return low;
}

// kPlayerRadius * part / sqrt(length2), rounded to the nearest whole unit,
// halves away from zero, for |part|^2 <= length2. With v that exact value,
// round(|v|) is the largest n with n - 1/2 <= |v|, that is (2n - 1)^2 <=
// 4 part^2 R^2 / length2; an integer compared with a quotient can be compared
// with its floor. Bounds: part^2 < 2^36 and R^2 = 2^24, so 4 part^2 R^2 < 2^62;
// the quotient is at most 4 R^2 = 2^26.
std::int32_t across(std::int64_t part, std::int64_t length2) {
    const std::int64_t radius2 = std::int64_t{kPlayerRadius} * kPlayerRadius;
    const std::int64_t quotient = 4 * part * part * radius2 / length2;
    const auto rounded = static_cast<std::int32_t>((integer_sqrt(quotient) + 1) / 2);
    return part < 0 ? -rounded : rounded;
}

}  // namespace

bool hidden(Vec2 from, Vec2 circle, Arena arena) {
    if (clear_line(from, circle, arena)) {
        return false;
    }
    const std::int64_t dx = circle.x - from.x;
    const std::int64_t dy = circle.y - from.y;
    const std::int64_t length2 = dx * dx + dy * dy;
    if (length2 == 0) {
        return false;
    }
    // Across the line, one radius each way: (-dy, dx) / length * radius.
    const std::int32_t side_x = across(-dy, length2);
    const std::int32_t side_y = across(dx, length2);
    return !clear_line(from, {circle.x + side_x, circle.y + side_y}, arena) &&
           !clear_line(from, {circle.x - side_x, circle.y - side_y}, arena);
}

bool ray_hits(Vec2 from, Vec2 aim, Vec2 target, Arena arena) {
    // Bounds, so that nothing overflows 64 bits: positions are within the
    // arena, below 2^18 units on each axis, so |d| < 2^18 per axis; the aim is
    // at most 127 < 2^7 per axis.
    //   along = d . aim                < 2 * 2^18 * 2^7 = 2^26
    //   cross = d x aim                < 2^26, and cross^2 < 2^52
    //   kPlayerRadius^2 * |aim|^2      < 2^24 * 2^15 = 2^39
    //   along * aim (closest point)    < 2^26 * 2^7 = 2^33
    const std::int64_t dx = target.x - from.x;
    const std::int64_t dy = target.y - from.y;
    const std::int64_t length2 = std::int64_t{aim.x} * aim.x + std::int64_t{aim.y} * aim.y;
    const std::int64_t along = dx * aim.x + dy * aim.y;
    const std::int64_t radius2 = std::int64_t{kPlayerRadius} * kPlayerRadius;
    Vec2 closest = from;
    if (along <= 0) {
        // The target is behind the shooter, or beside: only a target touching
        // the shooter is hit.
        if (dx * dx + dy * dy > radius2) {
            return false;
        }
    } else {
        // Distance from the ray, times |aim|, compared squared.
        const std::int64_t cross = dx * aim.y - dy * aim.x;
        if (cross * cross > radius2 * length2) {
            return false;
        }
        // The point of the ray closest to the target, rounded towards the
        // shooter: from + aim * along / |aim|^2.
        closest = {static_cast<std::int32_t>(from.x + aim.x * along / length2),
                   static_cast<std::int32_t>(from.y + aim.y * along / length2)};
    }
    return clear_line(from, closest, arena);
}

State step(const State& state, const Inputs& inputs) { return step(state, inputs, HitContext{}); }

State step(const State& state, const Inputs& inputs, const HitContext& context) {
    State next = state;
    ++next.tick;
    next.shots = {};

    // Every phase runs for both players before the next one starts, so that the
    // processing order gives neither of them an advantage.
    // Instant shots are judged on the positions at the start of the tick: the
    // last frame the players saw before pressing. So on a perfect network a
    // shot hits exactly when the shooter's screen showed it on target.
    const bool instant = next.rules.weapon == Weapon::kHitscan;
    if (instant) {
        for (int i = 0; i < kPlayerCount; ++i) {
            fire(next.players[i], inputs[i], next.rules.weapon, next.bullets[i], next.shots[i]);
        }
        for (int i = 0; i < kPlayerCount; ++i) {
            Shot& shot = next.shots[i];
            if (shot.fired) {
                const Vec2 target = context.target[i].value_or(next.players[1 - i].position);
                shot.hit = !context.miss[i] &&
                           ray_hits(shot.from, shot.aim, target, next.rules.arena);
            }
        }
    }
    for (int i = 0; i < kPlayerCount; ++i) {
        move_player(next.players[i], inputs[i], next.rules.arena);
    }
    for (Bullets& bullets : next.bullets) {
        move_bullets(bullets, next.rules.arena);
    }
    if (!instant) {
        for (int i = 0; i < kPlayerCount; ++i) {
            fire(next.players[i], inputs[i], next.rules.weapon, next.bullets[i], next.shots[i]);
        }
    }

    const bool first_hits = any_hit(next.bullets[0], next.players[1]) || next.shots[0].hit;
    const bool second_hits = any_hit(next.bullets[1], next.players[0]) || next.shots[1].hit;
    if (first_hits || second_hits) {
        State round = start_round(next.rules, static_cast<std::uint16_t>(next.round + 1));
        round.tick = next.tick;
        round.shots = next.shots;  // Still drawn on the first tick of the new round.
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
    const auto& [rules, tick, round, players, all_bullets, shots] = state;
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
    for (const Shot& shot : shots) {
        const auto& [fired, from, aim, hit] = shot;
        hash.add(fired ? 1U : 0U);
        hash.add(from);
        hash.add(aim);
        hash.add(hit ? 1U : 0U);
    }
    return hash.value();
}

}  // namespace sim
