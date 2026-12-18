#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <utility>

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
    return state;
}

int mirror(int buttons) {
    const int kept = buttons & (kUp | kDown | kFire);
    return kept | ((buttons & kLeft) != 0 ? kRight : 0) | ((buttons & kRight) != 0 ? kLeft : 0);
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
    // The mirrored inputs must give the mirrored game, at every tick.
    State game = initial_state();
    State mirrored = mirror(game);
    REQUIRE(game == mirrored);
    int first = 0;
    int second = 0;
    for (int i = 0; i < 2000; ++i) {
        if (i % 11 == 0) {
            first = (i * 7 / 11) % 32;
        }
        if (i % 17 == 0) {
            second = (i * 13 / 17) % 32;
        }
        game = step(game, hold(first, second));
        mirrored = step(mirrored, hold(mirror(second), mirror(first)));
        REQUIRE(mirrored == mirror(game));
    }
    CHECK(game.players[0].score + game.players[1].score > 0);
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
