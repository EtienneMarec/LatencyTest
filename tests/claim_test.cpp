#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "methods/server.hpp"

namespace {

constexpr sim::PlayerInput kNothing{};
constexpr sim::PlayerInput kWalkUp{.buttons = sim::kUp};
// In the open arena, the players start facing each other, at the same height.
constexpr sim::PlayerInput kFireRight{.buttons = sim::kFire, .aim_x = sim::kMaxAim, .aim_y = 0};
constexpr sim::PlayerInput kFireLeft{.buttons = sim::kFire, .aim_x = -sim::kMaxAim, .aim_y = 0};

constexpr std::uint32_t kFirstShot = sim::kRoundStartCooldown;

// One player's keys for a tick: what they press, the tick of the screen they
// press it on, and what that screen says of the shot.
struct Keys {
    sim::PlayerInput input = kNothing;
    std::uint32_t view = 0;
    protocol::Claim claim{};
};

// A server under claim with no buffer, fed by hand, as in rewind_test.cpp. It
// starts at `start`, the last tick before both players may fire.
struct Duel {
    methods::Server server;
    std::uint32_t tick = 0;
    std::uint32_t start = kFirstShot - 1;

    explicit Duel(methods::ClaimRule rule = {})
        : server(0, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kOpen},
                 methods::HitRule::kClaim, 0, rule) {
        wait_until(start);
    }

    void wait_until(std::uint32_t last) {
        while (tick < last) {
            play({});
        }
    }

    void play(const Keys& first, const Keys& second = {}) {
        ++tick;
        const Keys keys[] = {first, second};
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            protocol::InputMessage message{.tick = tick, .count = 1};
            message.inputs[0] = keys[player].input;
            message.view_ticks[0] = keys[player].view;
            message.claims[0] = keys[player].claim;
            server.receive(player, message);
        }
        static_cast<void>(server.tick());
    }

    // Where the server had a player at the tick of its newest state.
    [[nodiscard]] sim::Vec2 at(int player) const {
        return server.state().players[player].position;
    }
    [[nodiscard]] int score(int player) const { return server.state().players[player].score; }
    [[nodiscard]] const methods::ServerMetrics& metrics() const { return server.metrics(0); }
};

protocol::Claim hit_on(sim::Vec2 target) { return {.hit = true, .target = target}; }

// Player 1 stands still for 2 ticks, then walks up 40 px. Player 0 then fires
// on the screen of start + 2, claiming player 1 where that screen showed them,
// moved right by `offset_px`.
Duel shoot_ten_ticks_late(int offset_px, methods::ClaimRule rule = {}) {
    Duel duel(rule);
    duel.play({});
    duel.play({});
    sim::Vec2 shown = duel.at(1);
    shown.x += offset_px * sim::kUnitsPerPixel;
    for (int i = 0; i < 10; ++i) {
        duel.play({}, {.input = kWalkUp});
    }
    duel.play({.input = kFireRight, .view = duel.start + 2, .claim = hit_on(shown)});
    return duel;
}

}  // namespace

TEST_CASE("under claim, a hit that matches the server's past scores") {
    const Duel duel = shoot_ten_ticks_late(0);
    CHECK(duel.score(0) == 1);
    CHECK(duel.metrics().claim_gaps == std::vector<int>{0});
    CHECK(duel.metrics().claims_refused == std::array<int, 3>{});
}

TEST_CASE("under claim, a hit claimed further from the past than the tolerance is refused") {
    const Duel refused = shoot_ten_ticks_late(9);
    CHECK(refused.score(0) == 0);
    CHECK(refused.metrics().claims_refused[methods::kTooFar] == 1);
    CHECK(refused.metrics().claim_gaps == std::vector<int>{9});
    CHECK_FALSE(refused.server.state().shots[0].hit);
    CHECK(refused.server.state().shots[0].fired);

    const Duel given = shoot_ten_ticks_late(9, {.tolerance_px = 9});
    CHECK(given.score(0) == 1);
}

TEST_CASE("under claim, a miss is a miss, even where the present would hit") {
    Duel duel;
    duel.play({.input = kFireRight, .view = duel.start});
    CHECK(duel.server.state().shots[0].fired);
    CHECK(duel.score(0) == 0);

    // The same shot under present: the opponent is in the way.
    methods::Server present(0, {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kOpen});
    for (std::uint32_t tick = 1; tick <= duel.tick; ++tick) {
        protocol::InputMessage message{.tick = tick, .count = 1};
        message.inputs[0] = tick == duel.tick ? kFireRight : kNothing;
        present.receive(0, message);
        present.receive(1, {.tick = tick, .count = 1});
        static_cast<void>(present.tick());
    }
    CHECK(present.state().players[0].score == 1);
}

TEST_CASE("under claim, a hit claimed from a screen older than the limit is refused") {
    for (const int depth : {48, 49}) {
        CAPTURE(depth);
        Duel duel;
        duel.wait_until(duel.start + 60);
        // The server plays this input from its newest state.
        const auto view = static_cast<std::uint32_t>(duel.server.state().tick - depth);
        duel.play({.input = kFireRight, .view = view, .claim = hit_on(duel.at(1))});
        CHECK(duel.score(0) == (depth <= 48 ? 1 : 0));
        CHECK(duel.metrics().claims_refused[methods::kTooOld] == (depth <= 48 ? 0 : 1));
    }
}

TEST_CASE("under claim, a hit that walls block from the shooter's place is refused") {
    Duel duel;
    // Aimed up, at an opponent claimed to the right: no ray from the shooter.
    const sim::PlayerInput fire_up{.buttons = sim::kFire, .aim_x = 0, .aim_y = -sim::kMaxAim};
    duel.play({.input = fire_up, .view = duel.start, .claim = hit_on(duel.at(1))});
    CHECK(duel.score(0) == 0);
    CHECK(duel.metrics().claims_refused[methods::kBlocked] == 1);
}

// Player 1 kills player 0. Player 0, who has not seen it yet, fires `after`
// ticks later on the screen of the tick before their death, claiming a hit.
Duel trade_after(int after, methods::ClaimRule rule = {}) {
    Duel duel(rule);
    const std::uint32_t last_seen = duel.server.state().tick;
    const sim::Vec2 first = duel.at(0);
    const sim::Vec2 second = duel.at(1);
    duel.play({}, {.input = kFireLeft, .view = last_seen, .claim = hit_on(first)});
    REQUIRE(duel.score(1) == 1);
    for (int i = 0; i < after; ++i) {
        duel.play({});
    }
    duel.play({.input = kFireRight, .view = last_seen, .claim = hit_on(second)});
    return duel;
}

TEST_CASE("a dead shooter's hit claimed within the trade window scores, without a new round") {
    const Duel traded = trade_after(4);
    CHECK(traded.score(0) == 1);
    CHECK(traded.score(1) == 1);
    CHECK(traded.server.state().round == 1);
    CHECK(traded.metrics().trades == 1);

    const Duel late = trade_after(5);
    CHECK(late.score(0) == 0);
    CHECK(late.metrics().trades == 0);
    CHECK(late.metrics().claims_refused == std::array<int, 3>{});

    // A window of 0: only a claim played on the tick right after the death.
    CHECK(trade_after(0, {.trade_window_ticks = 0}).score(0) == 1);
    CHECK(trade_after(1, {.trade_window_ticks = 0}).score(0) == 0);
}

TEST_CASE("the winner of a round cannot trade in it") {
    Duel duel;
    const std::uint32_t last_seen = duel.server.state().tick;
    const sim::Vec2 second = duel.at(1);
    duel.play({.input = kFireRight, .view = last_seen, .claim = hit_on(second)});
    REQUIRE(duel.score(0) == 1);
    duel.play({.input = kFireRight, .view = last_seen, .claim = hit_on(second)});
    CHECK(duel.score(0) == 1);
    CHECK(duel.metrics().trades == 0);
}

TEST_CASE("a dead shooter trades once per round, and a claimed miss never trades") {
    Duel duel = trade_after(2);
    REQUIRE(duel.score(0) == 1);
    duel.play({.input = kFireRight, .view = duel.start, .claim = hit_on(duel.at(1))});
    CHECK(duel.score(0) == 1);
    CHECK(duel.metrics().trades == 1);

    Duel unclaimed;
    const std::uint32_t last_seen = unclaimed.server.state().tick;
    unclaimed.play({}, {.input = kFireLeft, .view = last_seen, .claim = hit_on(unclaimed.at(0))});
    unclaimed.play({.input = kFireRight, .view = last_seen});
    CHECK(unclaimed.score(0) == 0);
    CHECK(unclaimed.metrics().trades == 0);
}
