#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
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
    methods::Session game(net::Conditions{}, 1, rollback(0));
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
    methods::Session game(net::Conditions{}, 1, rollback(kDelay));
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

TEST_CASE("a desync is found, and the hash logs give its exact tick") {
    methods::Session game(net::kTargetConditions, 1, rollback(0));
    bots::RandomInputs bots(1);
    for (int i = 0; i < 1000; ++i) {
        game.tick(bots.next());
    }
    REQUIRE_FALSE(game.peer(0).desync_tick().has_value());
    REQUIRE_FALSE(game.peer(1).desync_tick().has_value());
    const std::uint32_t first_wrong = game.peer(0).confirmed_tick() + 1;
    game.inject_desync_for_test(0);

    // Each packet carries the hash of the sender's newest confirmed tick:
    // both peers notice within about a round trip.
    int waited = 0;
    while (!(game.peer(0).desync_tick() && game.peer(1).desync_tick()) && waited < 60) {
        game.tick(bots.next());
        ++waited;
    }
    MESSAGE("desync noticed by both peers after ", waited, " ticks");
    CHECK(waited <= 15);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CHECK(*game.peer(player).desync_tick() >= first_wrong);
    }

    // Not every hash crosses the network; the logs hold them all.
    const std::vector<std::uint64_t>& a = game.peer(0).confirmed_hashes();
    const std::vector<std::uint64_t>& b = game.peer(1).confirmed_hashes();
    const std::size_t common = std::min(a.size(), b.size());
    const auto [mismatch, unused] = std::mismatch(a.begin(), a.begin() + common, b.begin());
    CHECK(static_cast<std::uint32_t>(mismatch - a.begin()) + 1 == first_wrong);
    CHECK(game.peer(1).state() != game.peer(0).state());
}

TEST_CASE("a player who runs ahead waits until both are level") {
    // With a limit of 20, waiting at the limit cannot catch a 10 tick lead:
    // only the advantage exchange can.
    const auto lead_after = [](bool time_sync, int ticks) {
        methods::Settings settings = rollback(0, 20);
        settings.late_start_ticks = 10;
        settings.time_sync = time_sync;
        methods::Session game(net::kTargetConditions, 1, settings);
        bots::RandomInputs bots(1);
        for (int i = 0; i < ticks; ++i) {
            game.tick(bots.next());
        }
        return static_cast<int>(game.peer(0).newest_input_tick()) -
               static_cast<int>(game.peer(1).newest_input_tick());
    };
    CHECK(lead_after(false, 600) == 10);
    CHECK(std::abs(lead_after(true, 300)) <= 1);
    CHECK(std::abs(lead_after(true, 600)) <= 1);
}

TEST_CASE("after a late start, the match still ends on the same state") {
    methods::Settings settings = rollback(0);
    settings.late_start_ticks = 10;
    methods::Session game(net::kTargetConditions, 2, settings);
    play_match(game, 2);
    CHECK(game.peer(0).state() == game.true_state());
    CHECK(game.peer(1).state() == game.true_state());
    CHECK(game.peer(0).confirmed_hashes() == game.peer(1).confirmed_hashes());
    // With the default limit, the player who started first waits at the limit.
    CHECK(game.client_metrics(0).limit_waits >= 10);
}

TEST_CASE("with the default settings, rollback ends on the same state at the target conditions") {
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        CAPTURE(seed);
        methods::Session game(net::kTargetConditions, seed, {.method = methods::Method::kRollback});
        play_match(game, seed);
        CHECK(game.peer(0).state() == game.true_state());
        CHECK(game.peer(1).state() == game.true_state());
        CHECK(game.peer(0).confirmed_hashes() == game.peer(1).confirmed_hashes());
        CHECK(std::ranges::all_of(game.metrics(0).own_delays, [](int d) { return d == 2; }));
    }
}

TEST_CASE("replaying for a benchmark leaves the present as it was") {
    methods::Session game(net::Conditions{}, 1, rollback(0));
    bots::RandomInputs bots(3);
    for (int i = 0; i < 200; ++i) {
        game.tick(bots.next());
    }
    methods::RollbackPeer peer = game.peer(0);
    const sim::State before = peer.state();
    const std::vector<std::uint64_t> hashes = peer.confirmed_hashes();
    for (int depth = 1; depth <= 8; ++depth) {
        peer.replay_for_benchmark(depth);
        REQUIRE(peer.state() == before);
    }
    CHECK(peer.confirmed_hashes() == hashes);
    CHECK(peer.metrics().rollbacks.size() == game.peer(0).metrics().rollbacks.size());
}

namespace {
std::int64_t fake_clock() {
    static std::int64_t now = 0;
    return now += 100;
}
}  // namespace

TEST_CASE("timed work gives one sample per tick and machine, and changes nothing") {
    for (const methods::Method method :
         {methods::Method::kNaive, methods::Method::kPrediction, methods::Method::kRollback}) {
        methods::Settings settings;
        settings.method = method;
        methods::Session timed(net::kTargetConditions, 5, settings);
        methods::Session untimed(net::kTargetConditions, 5, settings);
        timed.time_work(fake_clock);
        bots::RandomInputs bots(5);
        for (int i = 0; i < 300; ++i) {
            const sim::Inputs pressed = bots.next();
            timed.tick(pressed);
            untimed.tick(pressed);
        }
        CHECK(timed.screen(0) == untimed.screen(0));
        CHECK(timed.screen(1) == untimed.screen(1));
        CHECK(timed.work(0).size() == 300);
        CHECK(timed.work(1).size() == 300);
        CHECK(timed.work(methods::Session::kServerMachine).size() ==
              (method == methods::Method::kRollback ? 0U : 300U));
        CHECK(untimed.work(0).empty());
        for (const methods::WorkSample& sample : timed.work(0)) {
            REQUIRE(sample.nanoseconds > 0);
        }
    }
}

TEST_CASE("with two networks, each peer's packets take their sender's latency") {
    // Player 1's packets take 25 ms, player 2's 100 ms: player 2's keys reach
    // player 1's screen later than the reverse.
    const methods::PlayerConditions conditions{
        net::Conditions{.latency = std::chrono::milliseconds(25)},
        net::Conditions{.latency = std::chrono::milliseconds(100)}};
    methods::Session game(conditions, 1, rollback(2));
    bots::RandomInputs bots(4);
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next());
    }
    const auto median = [](std::vector<int> delays) {
        REQUIRE(delays.size() > 40);
        std::ranges::sort(delays);
        return delays[delays.size() / 2];
    };
    CHECK(median(game.metrics(1).opponent_delays) == 6);  // 100 ms: 6 ticks.
    CHECK(median(game.metrics(0).opponent_delays) == 2);  // 25 ms, under the input delay of 2.
    CHECK(game.metrics(0).own_delays == std::vector<int>(game.metrics(0).own_delays.size(), 2));
}
