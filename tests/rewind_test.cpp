#include <doctest/doctest.h>

#include <cstdint>

#include "methods/server.hpp"

namespace {

constexpr sim::PlayerInput kNothing{};
constexpr sim::PlayerInput kWalkUp{.buttons = sim::kUp};
// In the open arena, player 0 starts facing player 1, at the same height.
constexpr sim::PlayerInput kFireRight{.buttons = sim::kFire, .aim_x = sim::kMaxAim, .aim_y = 0};

// Ticks into a round before a shot can be fired: the round start freeze, then
// one cooldown.
constexpr std::uint32_t kFirstShot = sim::kRoundStartCooldown;

// A server with no buffer, fed one input per player per tick by hand. It
// starts at `start`, the last tick before both players may fire.
struct Duel {
    methods::Server server;
    std::uint32_t tick = 0;
    std::uint32_t start = kFirstShot - 1;

    Duel(methods::HitRule rule, int limit_ticks)
        : server(0, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kOpen}, rule,
                 limit_ticks) {
        wait_until(start);
    }

    void wait_until(std::uint32_t last) {
        while (tick < last) {
            play(kNothing, 0);
        }
    }

    // Player 0 presses `shooter` on a screen showing tick `view`; player 1
    // presses `target`.
    void play(sim::PlayerInput shooter, std::uint32_t view, sim::PlayerInput target = kNothing) {
        ++tick;
        protocol::InputMessage first{.tick = tick, .count = 1};
        first.inputs[0] = shooter;
        first.view_ticks[0] = view;
        protocol::InputMessage second{.tick = tick, .count = 1};
        second.inputs[0] = target;
        server.receive(0, first);
        server.receive(1, second);
        static_cast<void>(server.tick());
    }

    [[nodiscard]] int score() const { return server.state().players[0].score; }
};

// Player 1 stands still for 2 ticks, then walks up for 10 (40 px, more than
// two radii). Player 0 then fires at them as their screen showed them at
// start + 2: 10 ticks before the tick the shot is played from.
int shoot_ten_ticks_late(methods::HitRule rule, int limit_ticks) {
    Duel duel(rule, limit_ticks);
    duel.play(kNothing, 0);
    duel.play(kNothing, 0);
    for (int i = 0; i < 10; ++i) {
        duel.play(kNothing, 0, kWalkUp);
    }
    duel.play(kFireRight, duel.start + 2);
    return duel.score();
}

}  // namespace

TEST_CASE("rewind tests a shot against the opponent the shooter saw, within the limit") {
    CHECK(shoot_ten_ticks_late(methods::HitRule::kRewind, 12) == 1);
    CHECK(shoot_ten_ticks_late(methods::HitRule::kRewind, 10) == 1);
    // Too deep: judged on the present, where the opponent has walked away.
    CHECK(shoot_ten_ticks_late(methods::HitRule::kRewind, 9) == 0);
    CHECK(shoot_ten_ticks_late(methods::HitRule::kPresent, 60) == 0);
}

TEST_CASE("under rewind, a shot pressed on a screen of an earlier round is dropped") {
    for (const methods::HitRule rule : {methods::HitRule::kPresent, methods::HitRule::kRewind}) {
        CAPTURE(static_cast<int>(rule));
        Duel duel(rule, 12);
        duel.play(kFireRight, duel.start);  // A hit: the next round starts now.
        REQUIRE(duel.score() == 1);
        const std::uint32_t round_start = duel.tick;
        duel.wait_until(round_start + kFirstShot - 1);
        duel.play(kFireRight, duel.start);  // The screen before the hit.
        if (rule == methods::HitRule::kRewind) {
            CHECK(duel.score() == 1);
            CHECK(duel.server.metrics(0).dropped_shots == 1);
            CHECK_FALSE(duel.server.state().shots[0].fired);
            // Held on: refused again, but counted once per cooldown.
            for (int i = 0; i < sim::kFireCooldownTicks - 1; ++i) {
                duel.play(kFireRight, duel.start);
            }
            CHECK(duel.score() == 1);
            CHECK(duel.server.metrics(0).dropped_shots == 1);
            duel.play(kFireRight, duel.start);
            CHECK(duel.server.metrics(0).dropped_shots == 2);
        } else {
            CHECK(duel.score() == 2);
            CHECK(duel.server.metrics(0).dropped_shots == 0);
        }
    }
}

TEST_CASE("under rewind, a shot on a screen of the current round is played") {
    Duel duel(methods::HitRule::kRewind, 12);
    duel.play(kFireRight, duel.start);
    const std::uint32_t round_start = duel.tick;  // The first state of the new round.
    duel.wait_until(round_start + kFirstShot - 1);
    duel.play(kFireRight, round_start);
    CHECK(duel.score() == 2);
    CHECK(duel.server.metrics(0).dropped_shots == 0);
}
