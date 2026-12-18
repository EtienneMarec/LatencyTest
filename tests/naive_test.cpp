#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

using namespace std::chrono_literals;

namespace {

net::Conditions round_trip(int milliseconds) {
    return {.latency = std::chrono::microseconds(milliseconds * 500)};
}

// No server buffer: the delay is the network's alone.
methods::Settings naive(int buffer_ticks) {
    return {.method = methods::Method::kNaive, .buffer_ticks = buffer_ticks};
}

const methods::Settings kNoBuffer = naive(0);

}  // namespace

TEST_CASE("on a perfect network, the naive method is a local game") {
    methods::Session game(net::Conditions{}, 1, kNoBuffer);
    bots::RandomInputs bots(1);
    sim::State local = sim::initial_state();
    for (int i = 0; i < 600; ++i) {
        const sim::Inputs pressed = bots.next();
        game.tick(pressed);
        local = sim::step(local, pressed);
        REQUIRE(game.server_state() == local);
        REQUIRE(game.screen(0) == local);
        REQUIRE(game.screen(1) == local);
    }
    CHECK(game.metrics(0).own_delays.size() > 20);
    for (const int delay : game.metrics(0).own_delays) {
        CHECK(delay == 0);
    }
    CHECK(game.server_metrics(0).missing_inputs == 0);
}

TEST_CASE("the delay follows the round trip") {
    // One way, the input waits for the first server tick after it lands, then
    // the state waits for the first client tick after it lands: each one way
    // trip is rounded up to whole ticks of 16.7 ms.
    const struct {
        int round_trip_ms;
        int delay_ticks;
    } cases[] = {{0, 0}, {50, 4}, {100, 6}, {150, 10}, {200, 12}, {300, 18}, {500, 30}};
    for (const auto& expected : cases) {
        CAPTURE(expected.round_trip_ms);
        methods::Session game(round_trip(expected.round_trip_ms), 1, kNoBuffer);
        bots::RandomInputs bots(2);
        for (int i = 0; i < 1200; ++i) {
            game.tick(bots.next());
        }
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const auto& delays = game.metrics(player).own_delays;
            REQUIRE(delays.size() > 40);
            CHECK(std::ranges::all_of(delays, [&](int d) { return d == expected.delay_ticks; }));
        }
    }
}

TEST_CASE("each player's delay follows their own network") {
    // Player 1 on 50 ms, player 2 on 200 ms: each one's own keys take their
    // own round trip; the opponent's keys take one trip up the other's link
    // and one down their own (100 ms + 25 ms, rounded to ticks each way).
    methods::Session game(methods::PlayerConditions{round_trip(50), round_trip(200)}, 1, kNoBuffer);
    bots::RandomInputs bots(2);
    for (int i = 0; i < 1200; ++i) {
        game.tick(bots.next());
    }
    const auto all = [](const std::vector<int>& delays, int ticks) {
        return delays.size() > 40 &&
               std::ranges::all_of(delays, [ticks](int d) { return d == ticks; });
    };
    CHECK(all(game.metrics(0).own_delays, 4));
    CHECK(all(game.metrics(1).own_delays, 12));
    CHECK(all(game.metrics(0).opponent_delays, 8));
    CHECK(all(game.metrics(1).opponent_delays, 8));
}

TEST_CASE("the measured delay is when the character starts moving on screen") {
    methods::Session game(round_trip(150), 1, kNoBuffer);
    std::int32_t start_x = 0;
    int moved_at = 0;
    for (int tick = 1; tick <= 100 && moved_at == 0; ++tick) {
        const sim::PlayerInput keys{static_cast<std::uint8_t>(tick >= 31 ? sim::kRight : 0)};
        game.tick({keys, sim::PlayerInput{}});
        if (tick == 1) {
            start_x = game.screen(0).players[0].position.x;
        }
        if (game.screen(0).players[0].position.x != start_x) {
            moved_at = tick;
        }
    }
    REQUIRE(game.metrics(0).own_delays.size() == 1);
    CHECK(moved_at - 31 == game.metrics(0).own_delays[0]);
    CHECK(moved_at - 31 == 10);
}

TEST_CASE("the server buffer adds its length to the delay") {
    for (int buffer = 0; buffer <= 4; ++buffer) {
        CAPTURE(buffer);
        methods::Session game(round_trip(150), 1, naive(buffer));
        bots::RandomInputs bots(2);
        for (int i = 0; i < 1200; ++i) {
            game.tick(bots.next());
        }
        const auto& delays = game.metrics(0).own_delays;
        REQUIRE(delays.size() > 40);
        CHECK(std::ranges::all_of(delays, [&](int d) { return d == 10 + buffer; }));
    }
}

TEST_CASE("at the target conditions, every key change is measured") {
    methods::Session game(net::kTargetConditions, 4, naive(2));
    bots::RandomInputs bots(4);
    for (int i = 0; i < 3000; ++i) {
        game.tick(bots.next());
    }
    // Hold the last keys until everything has arrived.
    const sim::Inputs held = bots.next();
    for (int i = 0; i < 120; ++i) {
        game.tick(held);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        const methods::PlayerMetrics& metrics = game.metrics(player);
        CHECK(game.unmeasured_own(player) == 0);
        std::vector<int> delays = metrics.own_delays;
        REQUIRE(delays.size() > 100);
        std::ranges::sort(delays);
        // Each way takes 75 ms +/- 10 ms, so at least 65 ms: 4 whole ticks.
        // The buffer adds 2 ticks to what the first input took.
        CHECK(delays.front() >= 10);
        CHECK(delays[delays.size() / 2] >= 11);
        CHECK(delays[delays.size() / 2] <= 13);
        CHECK(delays.back() <= 20);
        // Losses happened, and the history in each packet made up for them.
        CHECK(game.stats_to_server(player).lost > 50);
        CHECK(game.server_metrics(player).missing_inputs < 10);
    }
}

TEST_CASE("without a buffer, jitter makes the server miss inputs, and the screen shows it") {
    methods::Session game(net::kTargetConditions, 1, kNoBuffer);
    bots::RandomInputs bots(1);
    for (int i = 0; i < 3000; ++i) {
        game.tick(bots.next());
    }
    CHECK(game.server_metrics(0).missing_inputs > 500);
    std::vector<int> delays = game.metrics(0).own_delays;
    REQUIRE(!delays.empty());
    CHECK(std::ranges::max(delays) > 30);
}

TEST_CASE("screens never go back in time, and end on the server's state") {
    methods::Session game(net::kTargetConditions, 5, naive(2));
    bots::RandomInputs bots(5);
    std::uint32_t shown = 0;
    for (int i = 0; i < 3700; ++i) {
        game.tick(bots.next());
        REQUIRE(game.screen(1).tick >= shown);
        shown = game.screen(1).tick;
    }
    CHECK(game.server_state().tick == sim::kMatchTicks);
    CHECK(game.screen(0) == game.server_state());
    CHECK(game.screen(1) == game.server_state());
}

TEST_CASE("same seed, same game") {
    const auto play = [](std::uint64_t seed) {
        methods::Session game(net::kTargetConditions, seed, naive(2));
        bots::RandomInputs bots(6);
        for (int i = 0; i < 2000; ++i) {
            game.tick(bots.next());
        }
        return std::pair{sim::hash_state(game.server_state()), game.stats_to_server(0)};
    };
    CHECK(play(6) == play(6));
    // Other luck on the network. The game itself may stay the same: with a
    // buffer, the server plays the same inputs whatever the luck.
    CHECK(play(6).second != play(7).second);
}
