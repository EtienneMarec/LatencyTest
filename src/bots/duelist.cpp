#include "bots/duelist.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace bots {

namespace {

constexpr sim::Vec2 px(int x, int y) {
    return {x * sim::kUnitsPerPixel, y * sim::kUnitsPerPixel};
}

// Around the walls of kWalls, 30 px off each corner: farther than a radius.
constexpr std::array kWallsWaypoints = {
    px(420, 170), px(540, 170), px(420, 370), px(540, 370),  // Centre pillar.
    px(190, 50),  px(290, 50),  px(190, 230), px(290, 230),  // Left pair.
    px(190, 310), px(290, 310), px(190, 490), px(290, 490),
    px(670, 50),  px(770, 50),  px(670, 230), px(770, 230),  // Right pair.
    px(670, 310), px(770, 310), px(670, 490), px(770, 490),
    px(480, 60),  px(480, 480),
};

constexpr sim::Vec2 kPeekCorner = px(540, 250);
constexpr sim::Vec2 kCrossingLane = px(340, 295);

std::int64_t distance_squared(sim::Vec2 a, sim::Vec2 b) {
    const std::int64_t dx = std::int64_t{a.x} - b.x;
    const std::int64_t dy = std::int64_t{a.y} - b.y;
    return dx * dx + dy * dy;
}

// The one of the eight directions closest to (dx, dy): an axis is kept when
// it is at least half of the other.
std::uint8_t towards(sim::Vec2 from, sim::Vec2 to) {
    const std::int64_t dx = std::int64_t{to.x} - from.x;
    const std::int64_t dy = std::int64_t{to.y} - from.y;
    int buttons = 0;
    if (2 * std::llabs(dx) >= std::llabs(dy)) {
        buttons |= dx > 0 ? sim::kRight : (dx < 0 ? sim::kLeft : 0);
    }
    if (2 * std::llabs(dy) >= std::llabs(dx)) {
        buttons |= dy > 0 ? sim::kDown : (dy < 0 ? sim::kUp : 0);
    }
    return static_cast<std::uint8_t>(buttons);
}

bool reached(sim::Vec2 me, sim::Vec2 point) {
    return distance_squared(me, point) < distance_squared(px(0, 0), px(8, 8));
}

// Lengths are compared in floating point: no game rule depends on them, and
// sqrt is exact to the last bit on every compiler (IEEE 754).
double length(sim::Vec2 a, sim::Vec2 b) {
    return std::sqrt(static_cast<double>(distance_squared(a, b)));
}

// For each waypoint, the length of the shortest way from it to `goal` through
// waypoints in sight of each other (Dijkstra), or infinity.
std::array<double, kWallsWaypoints.size()> ways_to(sim::Vec2 goal, sim::Arena arena) {
    constexpr std::size_t kCount = kWallsWaypoints.size();
    std::array<double, kCount> way;
    std::array<bool, kCount> done{};
    for (std::size_t i = 0; i < kCount; ++i) {
        way[i] = sim::clear_line(kWallsWaypoints[i], goal, arena)
                     ? length(kWallsWaypoints[i], goal)
                     : std::numeric_limits<double>::infinity();
    }
    for (std::size_t round = 0; round < kCount; ++round) {
        std::size_t next = kCount;
        for (std::size_t i = 0; i < kCount; ++i) {
            if (!done[i] && (next == kCount || way[i] < way[next])) {
                next = i;
            }
        }
        done[next] = true;
        for (std::size_t i = 0; i < kCount; ++i) {
            if (!done[i] && sim::clear_line(kWallsWaypoints[i], kWallsWaypoints[next], arena)) {
                way[i] = std::min(way[i], way[next] + length(kWallsWaypoints[i], kWallsWaypoints[next]));
            }
        }
    }
    return way;
}

// The next point to walk to on the way to `goal`: the goal if no wall is in
// the way, else the waypoint kept so far, else the one in sight that starts
// the shortest way.
sim::Vec2 next_step(sim::Vec2 me, sim::Vec2 goal, sim::Arena arena,
                    std::optional<sim::Vec2>& waypoint) {
    if (sim::clear_line(me, goal, arena) || arena != sim::Arena::kWalls) {
        waypoint.reset();
        return goal;
    }
    if (waypoint && !reached(me, *waypoint) && sim::clear_line(me, *waypoint, arena)) {
        return *waypoint;
    }
    const auto way = ways_to(goal, arena);
    waypoint.reset();
    double shortest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < kWallsWaypoints.size(); ++i) {
        const sim::Vec2 candidate = kWallsWaypoints[i];
        if (reached(me, candidate) || !sim::clear_line(me, candidate, arena)) {
            continue;
        }
        const double total = length(me, candidate) + way[i];
        if (total < shortest) {
            shortest = total;
            waypoint = candidate;
        }
    }
    return waypoint.value_or(goal);
}

}  // namespace

sim::PlayerInput aim_towards(sim::Vec2 from, sim::Vec2 to, int error_x, int error_y) {
    const std::int64_t dx = std::int64_t{to.x} - from.x;
    const std::int64_t dy = std::int64_t{to.y} - from.y;
    const std::int64_t longest = std::max(std::llabs(dx), std::llabs(dy));
    if (longest == 0) {
        return {};
    }
    const auto scale = [longest](std::int64_t v, int error) {
        const std::int64_t half = v >= 0 ? longest / 2 : -longest / 2;
        const std::int64_t aim = (v * sim::kMaxAim + half) / longest + error;
        return static_cast<std::int8_t>(std::clamp<std::int64_t>(aim, -sim::kMaxAim, sim::kMaxAim));
    };
    return {.buttons = 0, .aim_x = scale(dx, error_x), .aim_y = scale(dy, error_y)};
}

sim::Inputs Duelist::next(const std::array<const sim::State*, sim::kPlayerCount>& screens) {
    sim::Inputs inputs;
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        inputs[i] = play(i, *screens[i]);
    }
    return inputs;
}

sim::PlayerInput Duelist::play(int player, const sim::State& seen) {
    // Drawn every tick, used or not.
    const int reaction = kMinReaction + random_.below(kMaxReaction - kMinReaction + 1);
    const int error_x = random_.below(2 * kAimError + 1) - kAimError;
    const int error_y = random_.below(2 * kAimError + 1) - kAimError;

    Mind& mind = minds_[player];
    const sim::Arena arena = seen.rules.arena;
    const sim::Vec2 me = seen.players[player].position;
    const sim::Vec2 them = seen.players[1 - player].position;
    if (!mind.started || mind.round != seen.round) {
        mind = Mind{.started = true, .round = seen.round, .last_seen = them, .previous = {-1, -1}};
    }

    const bool sight = sim::clear_line(me, them, arena);
    if (sight && !mind.in_sight) {
        mind.reaction_left = reaction;
        mind.error_x = static_cast<std::int8_t>(error_x);
        mind.error_y = static_cast<std::int8_t>(error_y);
    } else if (sight && mind.reaction_left > 0) {
        --mind.reaction_left;
    }
    mind.in_sight = sight;
    if (sight) {
        mind.last_seen = them;
    }

    const bool duel = arena == sim::Arena::kPeek || arena == sim::Arena::kCrossing;
    const bool moving = duel && sim::mover(arena, seen.round) == player;
    const bool runner = moving && arena == sim::Arena::kCrossing;

    sim::PlayerInput input;
    // Where to look when the opponent is not in sight.
    sim::Vec2 watch = mind.last_seen;
    if (duel && !moving) {
        watch = arena == sim::Arena::kPeek ? kPeekCorner : kCrossingLane;
    }
    if (sight) {
        input = aim_towards(me, them, mind.error_x, mind.error_y);
    } else {
        input = aim_towards(me, watch);
    }

    const bool ready = sight && mind.reaction_left == 0;
    if (ready && !runner) {
        input.buttons |= sim::kFire;
    }
    if (seen.shots[player].fired) {
        // A shot of ours is on screen: the next one gets a new error.
        mind.error_x = static_cast<std::int8_t>(error_x);
        mind.error_y = static_cast<std::int8_t>(error_y);
    }

    if (moving) {
        // Turn back at the arena's edge: where pressing on no longer moves.
        if (runner && me == mind.previous) {
            mind.going_up = !mind.going_up;
        }
        input.buttons |= mind.going_up ? sim::kUp : sim::kDown;
    } else if (!duel && !sight) {
        if (reached(me, mind.last_seen)) {
            mind.last_seen = them;  // Nobody here: look where they are now.
        }
        input.buttons |= towards(me, next_step(me, mind.last_seen, arena, mind.waypoint));
    }
    mind.previous = me;
    return input;
}

}  // namespace bots
