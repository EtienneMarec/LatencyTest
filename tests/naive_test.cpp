#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/naive.hpp"

using namespace std::chrono_literals;

namespace {

net::Conditions round_trip(int milliseconds) {
    return {.latency = std::chrono::microseconds(milliseconds * 500)};
}

}  // namespace

TEST_CASE("on a perfect network, the naive method is a local game") {
    methods::Naive game({}, 1);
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
    CHECK(game.metrics(0).delays.size() > 20);
    for (const int delay : game.metrics(0).delays) {
        CHECK(delay == 0);
    }
    CHECK(game.metrics(0).repeated_inputs == 0);
    CHECK(game.metrics(0).skipped_inputs == 0);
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
        methods::Naive game(round_trip(expected.round_trip_ms), 1);
        bots::RandomInputs bots(2);
        for (int i = 0; i < 1200; ++i) {
            game.tick(bots.next());
        }
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const auto& delays = game.metrics(player).delays;
            REQUIRE(delays.size() > 40);
            CHECK(std::ranges::all_of(delays, [&](int d) { return d == expected.delay_ticks; }));
        }
    }
}

TEST_CASE("the measured delay is when the character starts moving on screen") {
    methods::Naive game(round_trip(150), 1);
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
    REQUIRE(game.metrics(0).delays.size() == 1);
    CHECK(moved_at - 31 == game.metrics(0).delays[0]);
    CHECK(moved_at - 31 == 10);
}

TEST_CASE("at the target conditions, every key change is measured") {
    methods::Naive game(net::kTargetConditions, 4);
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
        CHECK(game.unmeasured_changes(player) == 0);
        std::vector<int> delays = metrics.delays;
        REQUIRE(delays.size() > 100);
        std::ranges::sort(delays);
        // Each way takes 75 ms +/- 10 ms, so at least 65 ms: 4 whole ticks.
        CHECK(delays.front() >= 8);
        CHECK(delays[delays.size() / 2] >= 10);
        CHECK(delays[delays.size() / 2] <= 11);
        CHECK(delays.back() <= 20);
        // Losses and jitter happened, and the server coped.
        CHECK(metrics.repeated_inputs > 50);
        CHECK(metrics.skipped_inputs > 50);
    }
}

TEST_CASE("screens never go back in time, and end on the server's state") {
    methods::Naive game(net::kTargetConditions, 5);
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
        methods::Naive game(net::kTargetConditions, seed);
        bots::RandomInputs bots(6);
        for (int i = 0; i < 2000; ++i) {
            game.tick(bots.next());
        }
        return sim::hash_state(game.server_state());
    };
    CHECK(play(6) == play(6));
    CHECK(play(6) != play(7));
}
