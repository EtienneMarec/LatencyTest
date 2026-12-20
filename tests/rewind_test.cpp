#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <vector>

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

namespace {

constexpr sim::PlayerInput kFireLeft{.buttons = sim::kFire, .aim_x = -sim::kMaxAim, .aim_y = 0};

// A server with no buffer whose players send back the newest state tick they
// have, player 0 `lags[0]` ticks after the server sent it, player 1 `lags[1]`.
struct Echoes {
    methods::Server server;
    std::uint32_t tick = 0;
    std::array<std::uint32_t, 2> lags;

    Echoes(methods::HitRule rule, std::array<std::uint32_t, 2> player_lags)
        : server(0, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kOpen}, rule, 12,
                 {}, 8),
          lags(player_lags) {}

    // Both players press `inputs` on a screen showing tick `view`.
    void play(std::array<sim::PlayerInput, 2> inputs = {}, std::uint32_t view = 0) {
        ++tick;
        const std::uint32_t now = server.state().tick;
        for (int player = 0; player < 2; ++player) {
            protocol::InputMessage message{.tick = tick, .count = 1};
            message.server_tick = now > lags[player] ? now - lags[player] : 0;
            message.inputs[0] = inputs[player];
            message.view_ticks[0] = view;
            server.receive(player, message);
        }
        static_cast<void>(server.tick());
    }
};

}  // namespace

TEST_CASE("the round trip is the median of the last 16 measures") {
    Echoes echoes(methods::HitRule::kPresent, {10, 2});
    CHECK_FALSE(echoes.server.round_trip(0).has_value());
    for (int i = 0; i < 30; ++i) {
        echoes.play();
    }
    CHECK(echoes.server.round_trip(0) == 10);
    CHECK(echoes.server.round_trip(1) == 2);
    // Player 0's connection gets better: 8 measures of 2 against 8 of 10 still
    // give 10, the upper middle one; the 9th gives 2.
    echoes.lags[0] = 2;
    for (int i = 0; i < 8; ++i) {
        echoes.play();
    }
    CHECK(echoes.server.round_trip(0) == 10);
    echoes.play();
    CHECK(echoes.server.round_trip(0) == 2);
}

TEST_CASE("a state sent back twice, or before a newer one, is measured once") {
    methods::Server server(0, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kOpen});
    for (std::uint32_t tick = 1; tick <= 10; ++tick) {
        protocol::InputMessage message{.tick = tick, .count = 1};
        server.receive(0, message);
        static_cast<void>(server.tick());
    }
    protocol::InputMessage echo{.tick = 11, .count = 1, .server_tick = 7};
    server.receive(0, echo);
    echo.tick = 12;
    server.receive(0, echo);  // The same state: a copy, or a newer state lost.
    echo.server_tick = 6;
    server.receive(0, echo);  // Overtaken by a newer one.
    echo.server_tick = 11;
    server.receive(0, echo);  // Not sent yet.
    CHECK(server.metrics(0).round_trips == std::vector<int>{3});
}

TEST_CASE("threshold compensates a player by their round trip, not by the shot") {
    // Both players fire at the other, on a screen 5 ticks old. Player 0's
    // round trip is 2 ticks, player 1's is 10: above the threshold of 8, so
    // their shot is judged in the present, though 5 ticks is within the
    // rewind limit of 12.
    for (const methods::HitRule rule : {methods::HitRule::kThreshold, methods::HitRule::kRewind}) {
        CAPTURE(static_cast<int>(rule));
        Echoes echoes(rule, {2, 10});
        while (echoes.tick < kFirstShot - 1) {
            echoes.play();
        }
        echoes.play({kFireRight, kFireLeft}, echoes.tick - 5);
        REQUIRE(echoes.server.state().shots[0].fired);
        REQUIRE(echoes.server.state().shots[1].fired);
        CHECK(echoes.server.rewound(0) == 5);
        if (rule == methods::HitRule::kThreshold) {
            CHECK_FALSE(echoes.server.rewound(1).has_value());
        } else {
            CHECK(echoes.server.rewound(1) == 5);
        }
    }
}

TEST_CASE("threshold compensates no one before the first measure") {
    Echoes echoes(methods::HitRule::kThreshold, {1'000, 1'000});
    while (echoes.tick < kFirstShot - 1) {
        echoes.play();
    }
    echoes.play({kFireRight, kFireLeft}, echoes.tick - 5);
    CHECK_FALSE(echoes.server.round_trip(0).has_value());
    CHECK_FALSE(echoes.server.rewound(0).has_value());
    CHECK_FALSE(echoes.server.rewound(1).has_value());
}

namespace {

// In kPeek, round 0: player 0 peeks from (480, 180), behind the wall, and
// player 1 holds at (860, 400). The server keeps 20 ticks of inputs, so it
// has the peeker's next 20 inputs when it plays one. Player 0 walks down for
// 30 ticks (to y = 300, out in the open), then up, or on down. Player 1
// fires, as client tick 42, at the peeker as their screen showed them at the
// turn (server tick 50), 11 ticks before the tick it is played from: the
// peeker has walked 44 px since.
struct Peek {
    static constexpr int kBuffer = 20;
    methods::Server server;
    std::uint32_t tick = 0;  // Client tick sent; played at server tick + kBuffer.

    explicit Peek(methods::HitRule rule)
        : server(kBuffer, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kPeek}, rule,
                 12) {}

    // Plays until the holder's shot has been played; returns the holder's
    // score.
    int play(bool back_up) {
        constexpr sim::PlayerInput kWalkDown{.buttons = sim::kDown};
        constexpr sim::PlayerInput kAimAtTurn{.buttons = sim::kFire, .aim_x = -127, .aim_y = -33};
        constexpr std::uint32_t kShot = 42;
        while (tick < kShot + kBuffer) {
            ++tick;
            protocol::InputMessage peeker{.tick = tick, .count = 1};
            peeker.inputs[0] = tick <= 30 ? kWalkDown : back_up ? kWalkUp : kWalkDown;
            protocol::InputMessage holder{.tick = tick, .count = 1};
            if (tick == kShot) {
                holder.inputs[0] = kAimAtTurn;
                holder.view_ticks[0] = 30 + kBuffer;
            }
            server.receive(0, peeker);
            server.receive(1, holder);
            static_cast<void>(server.tick());
        }
        return server.state().players[1].score;
    }
};

}  // namespace

TEST_CASE("per_shot rewinds a shot at a target out in the open on their own screen") {
    CHECK(Peek(methods::HitRule::kPresent).play(false) == 0);
    CHECK(Peek(methods::HitRule::kRewind).play(false) == 1);
    Peek per_shot(methods::HitRule::kPerShot);
    CHECK(per_shot.play(false) == 1);
    CHECK(per_shot.server.metrics(1).shots_cover_refused == 0);
}

TEST_CASE("per_shot judges in the present a target already back behind cover on their screen") {
    // The peeker turned back up: the server has played 11 steps up, and holds
    // 20 more, which take them back behind the wall on their own screen.
    CHECK(Peek(methods::HitRule::kPresent).play(true) == 0);
    CHECK(Peek(methods::HitRule::kRewind).play(true) == 1);
    Peek per_shot(methods::HitRule::kPerShot);
    CHECK(per_shot.play(true) == 0);
    CHECK(per_shot.server.metrics(1).shots_cover_refused == 1);
    CHECK_FALSE(per_shot.server.rewound(1).has_value());
}
