#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include "bots/random_inputs.hpp"
#include "sim/sim.hpp"

using namespace sim;

namespace {

Inputs hold(int first, int second = 0) {
    return {PlayerInput{static_cast<std::uint8_t>(first)},
            PlayerInput{static_cast<std::uint8_t>(second)}};
}

State run(State state, const Inputs& inputs, int ticks) {
    for (int i = 0; i < ticks; ++i) {
        state = step(state, inputs);
    }
    return state;
}

int bullets_in_flight(const State& state, int player) {
    return static_cast<int>(
        std::ranges::count_if(state.bullets[player], &Bullet::active));
}

int mirror(int buttons) {
    const int kept = buttons & (kUp | kDown | kFire);
    return kept | ((buttons & kLeft) != 0 ? kRight : 0) | ((buttons & kRight) != 0 ? kLeft : 0);
}

// The same game seen in a mirror: left becomes right, so the players trade seats.
State mirror(State state) {
    std::swap(state.players[0], state.players[1]);
    std::swap(state.bullets[0], state.bullets[1]);
    for (Player& player : state.players) {
        player.position.x = kArenaWidth - player.position.x;
        player.facing.x = -player.facing.x;
    }
    for (Bullets& bullets : state.bullets) {
        for (Bullet& bullet : bullets) {
            if (bullet.active) {
                bullet.position.x = kArenaWidth - bullet.position.x;
                bullet.velocity.x = -bullet.velocity.x;
            }
        }
    }
    std::swap(state.shots[0], state.shots[1]);
    for (Shot& shot : state.shots) {
        if (shot.fired) {
            shot.from.x = kArenaWidth - shot.from.x;
            shot.aim.x = -shot.aim.x;
        }
    }
    return state;
}

PlayerInput mirror(PlayerInput input) {
    return {.buttons = static_cast<std::uint8_t>(mirror(input.buttons)),
            .aim_x = static_cast<std::int8_t>(-input.aim_x),
            .aim_y = input.aim_y};
}

// A match under instant shots, at the first tick both players may fire.
State ready_to_fire(Arena arena) {
    State state = initial_state({.weapon = Weapon::kHitscan, .arena = arena});
    for (Player& player : state.players) {
        player.cooldown = 0;
    }
    return state;
}

}  // namespace

TEST_CASE("step advances by one tick and leaves its argument untouched") {
    const State before = initial_state();
    const State copy = before;

    const State after = step(before, hold(kRight | kFire, kUp));

    CHECK(after.tick == before.tick + 1);
    CHECK(before == copy);
}

TEST_CASE("players start apart, inside the arena, facing each other") {
    const State state = initial_state();

    CHECK(state.players[0].position == Vec2{kArenaWidth / 4, kArenaHeight / 2});
    CHECK(state.players[1].position == Vec2{3 * kArenaWidth / 4, kArenaHeight / 2});
    CHECK(state.players[0].facing == Vec2{1, 0});
    CHECK(state.players[1].facing == Vec2{-1, 0});
}

TEST_CASE("a held direction moves the player on the very next tick") {
    const State before = initial_state();

    const State after = step(before, hold(kRight, kUp));

    CHECK(after.players[0].position.x == before.players[0].position.x + kPlayerSpeed);
    CHECK(after.players[0].position.y == before.players[0].position.y);
    CHECK(after.players[1].position.y == before.players[1].position.y - kPlayerSpeed);
    CHECK(after.players[1].facing == Vec2{0, -1});
}

TEST_CASE("diagonals are as fast as straight lines, within 0.1%") {
    const State before = initial_state();

    const State after = step(before, hold(kRight | kDown));

    const std::int64_t dx = after.players[0].position.x - before.players[0].position.x;
    const std::int64_t dy = after.players[0].position.y - before.players[0].position.y;
    const std::int64_t straight = std::int64_t{kPlayerSpeed} * kPlayerSpeed;
    CHECK(dx == dy);
    CHECK(dx > 0);
    CHECK(std::abs(dx * dx + dy * dy - straight) * 1000 < 2 * straight);
}

TEST_CASE("opposite buttons cancel out and keep the facing direction") {
    const State before = initial_state();

    const State after = step(before, hold(kLeft | kRight | kUp | kDown));

    CHECK(after.players[0].position == before.players[0].position);
    CHECK(after.players[0].facing == before.players[0].facing);
}

TEST_CASE("walls stop the players") {
    const State corner = run(initial_state(), hold(kLeft | kUp, kRight | kDown), 600);

    CHECK(corner.players[0].position == Vec2{kPlayerRadius, kPlayerRadius});
    CHECK(corner.players[1].position ==
          Vec2{kArenaWidth - kPlayerRadius, kArenaHeight - kPlayerRadius});
}

TEST_CASE("firing follows the facing direction and respects the cooldown") {
    // Moving up first, so that the shots miss.
    State state = run(initial_state(), hold(kUp), 10);

    state = step(state, hold(kFire));
    REQUIRE(bullets_in_flight(state, 0) == 1);
    CHECK(state.bullets[0][0].position == state.players[0].position);
    CHECK(state.bullets[0][0].velocity == Vec2{0, -kBulletSpeed});

    state = run(state, hold(kFire), kFireCooldownTicks - 1);
    CHECK(bullets_in_flight(state, 0) == 1);
    state = step(state, hold(kFire));
    CHECK(bullets_in_flight(state, 0) == 2);
}

TEST_CASE("bullets vanish outside the arena and leave a clean slot") {
    State state = run(initial_state(), hold(kUp), 10);
    state = step(state, hold(kFire));

    state = run(state, hold(0), 120);

    CHECK(bullets_in_flight(state, 0) == 0);
    CHECK(state.bullets[0] == Bullets{});
}

TEST_CASE("firing without pause never runs out of bullet slots") {
    // Longest possible flight: from one side wall to the other, aiming along x.
    // Player 1 stays out of the way, in a corner.
    State state = run(initial_state(), hold(kLeft, kDown | kRight), 300);
    state = step(state, hold(kRight));

    int most = 0;
    for (int i = 0; i < 1000; ++i) {
        state = step(state, hold(kFire));
        most = std::max(most, bullets_in_flight(state, 0));
    }

    CHECK(most >= 5);
    CHECK(most < kMaxBulletsPerPlayer);
}

TEST_CASE("a hit scores one point and restarts the round") {
    State state = step(initial_state(), hold(kFire));
    int ticks = 1;
    while (state.players[0].score == 0 && ticks < 200) {
        state = step(state, hold(0));
        ++ticks;
    }

    // 480 px apart, contact at 480 - 21 px, 8 px per tick: 58 ticks of flight.
    CHECK(ticks == 1 + 58);
    State expected = initial_state();
    expected.tick = state.tick;
    expected.round = 1;
    expected.players[0].score = 1;
    CHECK(state == expected);
}

TEST_CASE("a bullet can be dodged after it was fired") {
    State state = step(initial_state(), hold(kFire));

    state = run(state, hold(0, kUp), 120);

    CHECK(state.players[0].score == 0);
    CHECK(bullets_in_flight(state, 0) == 0);
}

TEST_CASE("simultaneous hits score for both players") {
    const State state = run(initial_state(), hold(kFire, kFire), 1 + 58);

    CHECK(state.players[0].score == 1);
    CHECK(state.players[1].score == 1);
}

TEST_CASE("neither seat has an advantage") {
    // The mirrored inputs must give the mirrored game, at every tick, in the
    // open and among the walls of kWalls, which is its own mirror image.
    for (const Rules rules : {Rules{Weapon::kBullets, Arena::kOpen},
                              Rules{Weapon::kBullets, Arena::kWalls},
                              Rules{Weapon::kHitscan, Arena::kOpen},
                              Rules{Weapon::kHitscan, Arena::kWalls}}) {
        CAPTURE(rules.weapon);
        CAPTURE(rules.arena);
        State game = initial_state(rules);
        State mirrored = mirror(game);
        REQUIRE(game == mirrored);
        bots::RandomInputs bots(2026);
        for (int i = 0; i < 20'000; ++i) {
            Inputs inputs = bots.next();
            // Some free aim, so that the mirror is tested off the 8 directions.
            inputs[0].aim_x = static_cast<std::int8_t>((i * 7) % 255 - 127);
            inputs[0].aim_y = static_cast<std::int8_t>((i * 3) % 255 - 127);
            game = step(game, inputs);
            mirrored = step(mirrored, {mirror(inputs[1]), mirror(inputs[0])});
            REQUIRE(mirrored == mirror(game));
        }
        CHECK(game.players[0].score + game.players[1].score > 0);
    }
}

TEST_CASE("the match lasts 60 seconds") {
    State state = initial_state();
    state.tick = kMatchTicks - 1;
    CHECK_FALSE(match_over(state));
    CHECK(match_over(step(state, hold(0))));
}

TEST_CASE("the rules stay the same for the whole match, new rounds included") {
    CHECK(initial_state().rules == Rules{});
    // Open arena: Blue fires straight at Red, who stands still, and hits.
    const Rules rules{.weapon = Weapon::kHitscan, .arena = Arena::kOpen};
    State state = initial_state(rules);
    CHECK(state.rules == rules);
    for (int i = 0; i < 120 && state.players[0].score == 0; ++i) {
        state = step(state, hold(kFire, 0));
    }
    REQUIRE(state.players[0].score == 1);
    CHECK(state.rules == rules);
}

TEST_CASE("every arena starts both players in the open, facing somewhere") {
    for (int arena = 0; arena < kArenaCount; ++arena) {
        for (std::uint16_t round = 0; round < 2; ++round) {
            CAPTURE(arena);
            CAPTURE(round);
            const State state =
                start_round({.weapon = Weapon::kBullets, .arena = Arena(arena)}, round);
            CHECK(state.round == round);
            for (const Player& player : state.players) {
                CHECK_FALSE(overlaps_wall(player.position, kPlayerRadius, Arena(arena)));
                CHECK(player.facing != Vec2{});
            }
        }
    }
}

TEST_CASE("a player stops at a wall, and slides along it") {
    // Blue starts at x = 240 px, y = 270 px; the centre pillar of kWalls spans
    // x = 450 to 510 px and y = 200 to 340 px.
    const State start = initial_state({.weapon = Weapon::kBullets, .arena = Arena::kWalls});
    State state = run(start, hold(kRight), 100);
    const std::int32_t stopped = state.players[0].position.x;
    CHECK(stopped < 450 * kUnitsPerPixel - kPlayerRadius + 1);
    CHECK(stopped > 450 * kUnitsPerPixel - kPlayerRadius - kPlayerSpeed);
    CHECK(state.players[0].position.y == start.players[0].position.y);
    CHECK_FALSE(overlaps_wall(state.players[0].position, kPlayerRadius, Arena::kWalls));

    // Pushing into the wall and up: x stays, y moves, until past the corner.
    state = run(state, hold(kRight | kUp), 10);
    CHECK(state.players[0].position.x == stopped);
    CHECK(state.players[0].position.y < start.players[0].position.y);
    state = run(state, hold(kRight | kUp), 60);
    CHECK(state.players[0].position.x > stopped);  // Past the corner, free again.
}

TEST_CASE("slow bullets stop at walls") {
    // Blue fires right, at the centre pillar between the two players.
    State state = initial_state({.weapon = Weapon::kBullets, .arena = Arena::kWalls});
    state = step(state, hold(kFire));
    REQUIRE(bullets_in_flight(state, 0) == 1);
    state = run(state, hold(0), 40);  // 210 px to the pillar at 8 px a tick.
    CHECK(bullets_in_flight(state, 0) == 0);
    CHECK(state.bullets[0] == Bullets{});
    CHECK(state.players[1].score == 0);
    CHECK(state.players[0].score == 0);
}

TEST_CASE("in the duel arenas, the roles swap every round") {
    for (const Arena arena : {Arena::kPeek, Arena::kCrossing}) {
        CAPTURE(arena);
        CHECK(mover(arena, 0) == 0);
        CHECK(mover(arena, 1) == 1);
        CHECK(mover(arena, 2) == 0);
        const Rules rules{.weapon = Weapon::kBullets, .arena = arena};
        const State even = start_round(rules, 0);
        const State odd = start_round(rules, 1);
        CHECK(odd.players[0] == even.players[1]);
        CHECK(odd.players[1] == even.players[0]);
        CHECK(initial_state(rules) == even);
    }
    CHECK(mover(Arena::kOpen, 1) == 0);
    CHECK(mover(Arena::kWalls, 1) == 0);
}

TEST_CASE("a hit starts the next round") {
    State state = initial_state();
    while (state.players[0].score == 0 && state.tick < 200) {
        state = step(state, hold(kFire));
    }
    REQUIRE(state.players[0].score == 1);
    CHECK(state.round == 1);
    CHECK(state.players[0].position == start_round({}, 1).players[0].position);
}

namespace {

constexpr Vec2 at(std::int32_t x_px, std::int32_t y_px) {
    return {x_px * kUnitsPerPixel, y_px * kUnitsPerPixel};
}

Inputs fire_at(Vec2 aim_first, Vec2 aim_second, bool first = true, bool second = false) {
    Inputs inputs;
    inputs[0] = {.buttons = static_cast<std::uint8_t>(first ? kFire : 0),
                 .aim_x = static_cast<std::int8_t>(aim_first.x),
                 .aim_y = static_cast<std::int8_t>(aim_first.y)};
    inputs[1] = {.buttons = static_cast<std::uint8_t>(second ? kFire : 0),
                 .aim_x = static_cast<std::int8_t>(aim_second.x),
                 .aim_y = static_cast<std::int8_t>(aim_second.y)};
    return inputs;
}

}  // namespace

TEST_CASE("an instant shot hits within one player radius of the ray, and no further") {
    const Vec2 from = at(100, 100);
    const Vec2 right{kMaxAim, 0};
    CHECK(ray_hits(from, right, {from.x + 1000, from.y + kPlayerRadius}, Arena::kOpen));
    CHECK_FALSE(ray_hits(from, right, {from.x + 1000, from.y + kPlayerRadius + 1}, Arena::kOpen));
    CHECK(ray_hits(from, right, {from.x + 1000, from.y - kPlayerRadius}, Arena::kOpen));
    CHECK_FALSE(ray_hits(from, right, {from.x + 1000, from.y - kPlayerRadius - 1}, Arena::kOpen));
    // Behind the shooter: missed, however close to the line.
    CHECK_FALSE(ray_hits(from, right, {from.x - 10'000, from.y}, Arena::kOpen));
    // Touching the shooter: hit whatever the aim.
    CHECK(ray_hits(from, right, {from.x - kPlayerRadius, from.y}, Arena::kOpen));
}

TEST_CASE("an instant shot agrees with real-number geometry everywhere in the arena") {
    // Random shooters, aims and targets, compared with doubles. Cases within
    // 2 units of the edge are skipped: rounding may decide those either way.
    std::uint64_t seed = 12345;
    const auto next = [&seed](std::int32_t below) {
        seed = seed * 6364136223846793005U + 1442695040888963407U;
        return static_cast<std::int32_t>((seed >> 33) % static_cast<std::uint64_t>(below));
    };
    int hits = 0;
    int checked = 0;
    for (int i = 0; i < 200'000; ++i) {
        const Vec2 from{next(kArenaWidth + 1), next(kArenaHeight + 1)};
        const Vec2 target{next(kArenaWidth + 1), next(kArenaHeight + 1)};
        Vec2 aim{next(2 * kMaxAim + 1) - kMaxAim, next(2 * kMaxAim + 1) - kMaxAim};
        if (i % 10 == 0) {  // Aim near the target, so that hits are common.
            const double dx = target.x - from.x;
            const double dy = target.y - from.y;
            const double scale = kMaxAim / std::max({std::abs(dx), std::abs(dy), 1.0});
            aim = {static_cast<std::int32_t>(dx * scale), static_cast<std::int32_t>(dy * scale)};
        }
        if (aim == Vec2{}) {
            continue;
        }
        const double dx = target.x - from.x;
        const double dy = target.y - from.y;
        const double length = std::hypot(aim.x, aim.y);
        const double along = (dx * aim.x + dy * aim.y) / length;
        const double distance =
            along > 0 ? std::abs(dx * aim.y - dy * aim.x) / length : std::hypot(dx, dy);
        if (std::abs(distance - kPlayerRadius) < 2.0) {
            continue;
        }
        const bool expected = distance < kPlayerRadius;
        REQUIRE(ray_hits(from, aim, target, Arena::kOpen) == expected);
        hits += expected ? 1 : 0;
        ++checked;
    }
    CHECK(checked > 190'000);
    CHECK(hits > 10'000);
}

TEST_CASE("walls block instant shots and lines of sight") {
    // kWalls: the centre pillar spans x = 450 to 510 px, y = 200 to 340 px.
    CHECK_FALSE(clear_line(at(240, 270), at(720, 270), Arena::kWalls));
    CHECK(clear_line(at(240, 270), at(720, 270), Arena::kOpen));
    CHECK(clear_line(at(240, 50), at(720, 50), Arena::kWalls));
    CHECK_FALSE(clear_line(at(240, 150), at(240, 470), Arena::kWalls));  // Left pair.
    CHECK_FALSE(ray_hits(at(240, 270), {kMaxAim, 0}, at(720, 270), Arena::kWalls));
    CHECK(ray_hits(at(240, 270), {kMaxAim, 0}, at(720, 270), Arena::kOpen));
    // A target just past the edge of the pillar, seen past its corner.
    CHECK(ray_hits(at(300, 180), {kMaxAim, 0}, at(680, 180), Arena::kWalls));
    // The ray is stopped at the point closest to the target: a wall beyond
    // the target does not matter.
    CHECK(ray_hits(at(300, 270), {kMaxAim, 0}, at(400, 270), Arena::kWalls));
}

TEST_CASE("the duel arenas hide the mover at the start of each round") {
    for (const Arena arena : {Arena::kPeek, Arena::kCrossing}) {
        CAPTURE(arena);
        for (std::uint16_t round = 0; round < 2; ++round) {
            const State state = start_round({.weapon = Weapon::kHitscan, .arena = arena}, round);
            const int moving = mover(arena, round);
            CHECK_FALSE(clear_line(state.players[0].position, state.players[1].position, arena));
            // Even aimed straight at it, the holder cannot hit the mover.
            const Vec2 from = state.players[1 - moving].position;
            const Vec2 target = state.players[moving].position;
            const Vec2 d{(target.x - from.x) / 2048, (target.y - from.y) / 2048};
            CHECK_FALSE(ray_hits(from, d, target, arena));
        }
    }
}

TEST_CASE("an instant shot scores at once, with the aim or the facing") {
    // kOpen: Blue at (240, 270) faces right, Red at (720, 270).
    const State start = ready_to_fire(Arena::kOpen);
    State state = step(start, fire_at({0, 0}, {0, 0}));  // Aim (0, 0): the facing.
    CHECK(state.players[0].score == 1);
    CHECK(state.round == 1);
    CHECK(state.shots[0] == Shot{.fired = true, .from = at(240, 270), .aim = {kMaxAim, 0}, .hit = true});

    state = step(start, fire_at({kMaxAim, 20}, {0, 0}));  // Off by 20 / 127 of 480 px.
    CHECK(state.players[0].score == 0);
    CHECK(state.shots[0].fired);
    CHECK_FALSE(state.shots[0].hit);
    CHECK(state.players[0].cooldown == kFireCooldownTicks);
    state = step(state, fire_at({kMaxAim, 0}, {0, 0}));  // Cooling down: no shot.
    CHECK(state.shots[0] == Shot{});
}

TEST_CASE("shots on the same tick trade") {
    const State start = ready_to_fire(Arena::kOpen);
    const State state = step(start, fire_at({kMaxAim, 0}, {-kMaxAim, 0}, true, true));
    CHECK(state.players[0].score == 1);
    CHECK(state.players[1].score == 1);
    CHECK(state.round == 1);
    CHECK(state.shots[0].hit);
    CHECK(state.shots[1].hit);
}

TEST_CASE("the hit context moves the target a shot is tested against") {
    const State start = ready_to_fire(Arena::kOpen);
    // Aimed 100 px above Red: a miss, unless Red is looked for there.
    const Vec2 high{kMaxAim, -26};  // 480 px right, ~98 px up.
    CHECK(step(start, fire_at(high, {0, 0})).players[0].score == 0);
    HitContext context;
    context.target[0] = at(720, 172);
    CHECK(step(start, fire_at(high, {0, 0}), context).players[0].score == 1);
    // Straight at Red, but Red is looked for elsewhere: a miss.
    context.target[0] = at(720, 400);
    CHECK(step(start, fire_at({kMaxAim, 0}, {0, 0}), context).players[0].score == 0);
    // The context of the other player changes nothing for this one.
    HitContext other;
    other.target[1] = at(0, 0);
    CHECK(step(start, fire_at({kMaxAim, 0}, {0, 0}), other).players[0].score == 1);
}

TEST_CASE("slow bullets leave no shots") {
    bots::RandomInputs bots(3);
    State state = initial_state();
    for (int i = 0; i < 2000; ++i) {
        state = step(state, bots.next());
        REQUIRE(state.shots[0] == Shot{});
        REQUIRE(state.shots[1] == Shot{});
    }
}

TEST_CASE("under instant shots, a round starts frozen, then without fire") {
    // Blue holds right and fire, aimed at Red; Red holds up.
    const Inputs held{PlayerInput{.buttons = kRight | kFire, .aim_x = kMaxAim, .aim_y = 0},
                      PlayerInput{.buttons = kUp}};
    const State start = initial_state({.weapon = Weapon::kHitscan, .arena = Arena::kOpen});
    State state = start;
    for (int tick = 1; tick <= kFreezeTicks; ++tick) {
        state = step(state, held);
        CHECK(state.players[0].position == start.players[0].position);
        CHECK(state.players[1].position == start.players[1].position);
        CHECK_FALSE(state.shots[0].fired);
    }
    for (int tick = kFreezeTicks + 1; tick < kRoundStartCooldown; ++tick) {
        const State before = state;
        state = step(state, held);
        CHECK(state.players[0].position != before.players[0].position);
        CHECK(state.players[1].position != before.players[1].position);
        CHECK_FALSE(state.shots[0].fired);
    }
    // Red walked 80 px up: aimed at their spawn, the first shot misses.
    state = step(state, held);
    CHECK(state.shots[0].fired);
    CHECK_FALSE(state.shots[0].hit);

    // A new round freezes both players again.
    State hit = ready_to_fire(Arena::kOpen);
    hit = step(hit, Inputs{PlayerInput{.buttons = kFire, .aim_x = kMaxAim, .aim_y = 0}, {}});
    REQUIRE(hit.round == 1);
    CHECK(hit.players[0].cooldown == kRoundStartCooldown);
    CHECK(hit.players[1].cooldown == kRoundStartCooldown);
}

TEST_CASE("a fire button held on the opponent's spawn scores once per round, not every tick") {
    const Inputs held{PlayerInput{.buttons = kFire, .aim_x = kMaxAim, .aim_y = 0}, {}};
    const State end =
        run(initial_state({.weapon = Weapon::kHitscan, .arena = Arena::kOpen}), held, 600);
    CHECK(end.players[0].score == 600 / kRoundStartCooldown);
}

TEST_CASE("slow bullets have no round start freeze") {
    const State start = initial_state({.weapon = Weapon::kBullets, .arena = Arena::kOpen});
    CHECK(start.players[0].cooldown == 0);
    const State moved = step(start, Inputs{PlayerInput{.buttons = kRight | kFire}, {}});
    CHECK(moved.players[0].position != start.players[0].position);
    CHECK(bullets_in_flight(moved, 0) == 1);
}

namespace {

// The cover test as the measures first wrote it, in floating point.
bool hidden_in_doubles(sim::Vec2 from, sim::Vec2 circle, sim::Arena arena) {
    if (sim::clear_line(from, circle, arena)) {
        return false;
    }
    const double dx = static_cast<double>(circle.x) - from.x;
    const double dy = static_cast<double>(circle.y) - from.y;
    const double length = std::sqrt(dx * dx + dy * dy);
    if (length == 0.0) {
        return false;
    }
    const auto side_x = static_cast<std::int32_t>(std::lround(-dy / length * sim::kPlayerRadius));
    const auto side_y = static_cast<std::int32_t>(std::lround(dx / length * sim::kPlayerRadius));
    return !sim::clear_line(from, {circle.x + side_x, circle.y + side_y}, arena) &&
           !sim::clear_line(from, {circle.x - side_x, circle.y - side_y}, arena);
}

}  // namespace

TEST_CASE("a circle is hidden when its centre and both sides are, in integers") {
    // In kPeek, the holder's spawn sees the mover's spawn not at all, and a
    // circle whose edge pokes out past the wall's end is not hidden.
    const sim::Vec2 holder{860 * sim::kUnitsPerPixel, 400 * sim::kUnitsPerPixel};
    CHECK(sim::hidden(holder, {480 * sim::kUnitsPerPixel, 180 * sim::kUnitsPerPixel},
                      sim::Arena::kPeek));
    CHECK_FALSE(sim::hidden(holder, {480 * sim::kUnitsPerPixel, 300 * sim::kUnitsPerPixel},
                            sim::Arena::kPeek));
    CHECK_FALSE(sim::hidden(holder, holder, sim::Arena::kPeek));
    // The same answers as the floating point version, on a grid of 3 px steps
    // with odd offsets, from several places, in every arena with walls.
    int compared = 0;
    int hidden_count = 0;
    for (const sim::Arena arena : {sim::Arena::kWalls, sim::Arena::kPeek, sim::Arena::kCrossing}) {
        for (const sim::Vec2 from : {holder, sim::Vec2{100'001, 70'003}, sim::Vec2{200'017, 30'011}}) {
            for (std::int32_t x = 17; x < 960 * sim::kUnitsPerPixel; x += 3 * 256 + 1) {
                for (std::int32_t y = 29; y < 540 * sim::kUnitsPerPixel; y += 3 * 256 + 3) {
                    const bool integer = sim::hidden(from, {x, y}, arena);
                    CHECK(integer == hidden_in_doubles(from, {x, y}, arena));
                    ++compared;
                    hidden_count += integer ? 1 : 0;
                }
            }
        }
    }
    MESSAGE(compared, " circles compared, ", hidden_count, " hidden");
}
