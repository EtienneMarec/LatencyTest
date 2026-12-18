#include <doctest/doctest.h>

#include <algorithm>
#include <deque>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

namespace {

methods::Settings rollback(int input_delay_ticks, int rollback_limit = 8) {
    return {.method = methods::Method::kRollback,
            .input_delay_ticks = input_delay_ticks,
            .rollback_limit = rollback_limit};
}

// Plays a match between random bots, then holds the last keys until
// everything has arrived.
void play_match(methods::Session& game, std::uint64_t bot_seed) {
    bots::RandomInputs bots(bot_seed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.true_state())) {
        pressed = bots.next();
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

int deepest(const methods::Session& game) {
    int deepest = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        for (const int depth : game.client_metrics(player).rollbacks) {
            deepest = std::max(deepest, depth);
        }
    }
    return deepest;
}

}  // namespace

TEST_CASE("on a perfect network, rollback is a local game") {
    methods::Session game({}, 1, rollback(0));
    bots::RandomInputs bots(1);
    sim::State local = sim::initial_state();
    for (int i = 0; i < 600; ++i) {
        const sim::Inputs pressed = bots.next();
        game.tick(pressed);
        local = sim::step(local, pressed);
        REQUIRE(game.screen(0) == local);
        REQUIRE(game.screen(1) == local);
        REQUIRE(game.true_state() == local);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        REQUIRE(!metrics.own_delays.empty());
        CHECK(std::ranges::all_of(metrics.own_delays, [](int d) { return d == 0; }));
        CHECK(std::ranges::all_of(metrics.opponent_delays, [](int d) { return d == 0; }));
        CHECK(game.client_metrics(player).rollbacks.empty());
        CHECK(game.peer(player).confirmed_tick() == 600);
    }
}

TEST_CASE("the input delay plays every key that many ticks later, on both screens") {
    constexpr int kDelay = 2;
    methods::Session game({}, 1, rollback(kDelay));
    bots::RandomInputs bots(1);
    sim::State local = sim::initial_state();
    std::deque<sim::Inputs> delayed(kDelay, sim::Inputs{});
    for (int i = 0; i < 600; ++i) {
        const sim::Inputs pressed = bots.next();
        game.tick(pressed);
        delayed.push_back(pressed);
        local = sim::step(local, delayed.front());
        delayed.pop_front();
        REQUIRE(game.screen(0) == local);
        REQUIRE(game.screen(1) == local);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        CHECK(std::ranges::all_of(metrics.own_delays, [](int d) { return d == kDelay; }));
        CHECK(std::ranges::all_of(metrics.opponent_delays, [](int d) { return d == kDelay; }));
    }
}

TEST_CASE("with latency, own keys show at once and the opponent's after one trip") {
    // 100 ms each way is 6 ticks: the packet waits for the first tick after it
    // lands. No loss: the guess is wrong only when the opponent changes keys.
    methods::Session game({.latency = std::chrono::microseconds(100'000)}, 1, rollback(0));
    play_match(game, 3);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        CHECK(std::ranges::all_of(metrics.own_delays, [](int d) { return d == 0; }));
        CHECK(std::ranges::all_of(metrics.opponent_delays, [](int d) { return d == 6; }));
        const std::vector<int>& rollbacks = game.client_metrics(player).rollbacks;
        REQUIRE(!rollbacks.empty());
        // A change is found out one trip later: 6 ticks to play again. Except
        // maybe the last one, found once the match is over: no new tick is
        // played any more, so there are fewer to play again.
        CHECK(std::all_of(rollbacks.begin(), rollbacks.end() - 1, [](int d) { return d == 6; }));
        CHECK(rollbacks.back() <= 6);
    }
}

TEST_CASE("at the target conditions, both peers end on the same state") {
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        CAPTURE(seed);
        methods::Session game(net::kTargetConditions, seed, rollback(0));
        play_match(game, seed);
        const sim::State& truth = game.true_state();
        REQUIRE(truth.tick == sim::kMatchTicks);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const methods::RollbackPeer& peer = game.peer(player);
            CHECK(peer.confirmed_tick() == sim::kMatchTicks);
            CHECK(peer.state() == truth);
            CHECK(game.screen(player) == truth);
            CHECK_FALSE(peer.desync_tick().has_value());
            CHECK(game.unmeasured_own(player) == 0);
            CHECK(game.unmeasured_opponent(player) == 0);
        }
        CHECK(game.peer(0).confirmed_hashes() == game.peer(1).confirmed_hashes());
        CHECK(game.peer(0).confirmed_hashes().back() == sim::hash_state(truth));
        CHECK(deepest(game) <= 8);
    }
}

TEST_CASE("a player never plays more ticks with guessed keys than the limit") {
    methods::Session game(net::kTargetConditions, 1, rollback(0, 3));
    play_match(game, 1);
    CHECK(deepest(game) <= 3);
    // 75 ms each way is more than 3 ticks: the players have to wait.
    CHECK(game.client_metrics(0).limit_waits > 0);
    CHECK(game.peer(0).state() == game.true_state());
    CHECK(game.peer(1).state() == game.true_state());
}

TEST_CASE("same seed, same rollback game") {
    methods::Session a(net::kTargetConditions, 5, rollback(1));
    methods::Session b(net::kTargetConditions, 5, rollback(1));
    play_match(a, 5);
    play_match(b, 5);
    CHECK(a.peer(0).confirmed_hashes() == b.peer(0).confirmed_hashes());
    CHECK(a.client_metrics(0).rollbacks == b.client_metrics(0).rollbacks);
    CHECK(a.metrics(1).own_delays == b.metrics(1).own_delays);
}
