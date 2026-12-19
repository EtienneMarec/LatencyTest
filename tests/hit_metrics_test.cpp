#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>

#include "bots/duelist.hpp"
#include "methods/session.hpp"

namespace {

net::Conditions round_trip(int milliseconds) {
    return {.latency = std::chrono::microseconds(milliseconds * 500)};
}

methods::Settings duel(methods::Method method, sim::Arena arena) {
    methods::Settings settings{.method = method};
    settings.rules = {.weapon = sim::Weapon::kHitscan, .arena = arena};
    if (method == methods::Method::kRollback) {
        settings.input_delay_ticks = 0;
    } else {
        settings.buffer_ticks = 0;
        settings.interpolation_ticks = 0;
    }
    return settings;
}

void play_duel(methods::Session& game, std::uint64_t seed) {
    bots::Duelist bots(seed);
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next({&game.screen(0), &game.screen(1)}));
    }
    for (int i = 0; i < 120; ++i) {
        game.tick({});
    }
}

}  // namespace

constexpr methods::Method kMethods[] = {methods::Method::kNaive, methods::Method::kPrediction,
                                        methods::Method::kRollback};
constexpr sim::Arena kDuelArenas[] = {sim::Arena::kPeek, sim::Arena::kCrossing, sim::Arena::kWalls};

TEST_CASE("on a perfect network, every shot is judged as its shooter saw it") {
    for (const methods::Method method : kMethods) {
        for (const sim::Arena arena : kDuelArenas) {
            const std::string method_name(methods::name(method));
            CAPTURE(method_name);
            CAPTURE(static_cast<int>(arena));
            methods::Session game(net::Conditions{}, 1, duel(method, arena));
            play_duel(game, 1);
            int hits = 0;
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const methods::PlayerMetrics& metrics = game.metrics(player);
                CHECK(metrics.seen_refused == 0);
                CHECK(metrics.unseen_given == 0);
                CHECK(metrics.shots_unjudged == 0);
                CHECK(metrics.shots_seen_hit == metrics.shots_hit);
                CHECK(metrics.hits_behind_cover == 0);
                CHECK(metrics.hits_taken == game.true_state().players[1 - player].score);
                hits += metrics.shots_hit;
            }
            CHECK(hits > 10);
        }
    }
}

TEST_CASE("rounds are counted by role, and add up to the score") {
    for (const sim::Arena arena : kDuelArenas) {
        methods::Settings settings = duel(methods::Method::kPrediction, arena);
        settings.buffer_ticks = 2;
        settings.interpolation_ticks = 3;
        methods::Session game(methods::PlayerConditions{round_trip(30), round_trip(100)}, 2,
                              settings);
        play_duel(game, 2);
        const sim::State& end = game.true_state();
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const methods::PlayerMetrics& metrics = game.metrics(player);
            CHECK(metrics.rounds[0] + metrics.rounds[1] == end.round);
            CHECK(metrics.rounds_won[0] + metrics.rounds_won[1] == end.players[player].score);
        }
        if (arena != sim::Arena::kWalls) {
            // Roles swap each round.
            CHECK(std::abs(game.metrics(0).rounds[0] - game.metrics(0).rounds[1]) <= 1);
            CHECK(game.metrics(0).rounds[0] == game.metrics(1).rounds[1]);
        }
    }
}

namespace {

// Seen hits and refused ones at 30 ms ([0]) and at 200 ms ([1]), over two
// matches played both ways round, so that each ping plays each role.
struct Refusals {
    std::array<int, 2> seen{};
    std::array<int, 2> refused{};

    double share(int ping) const { return static_cast<double>(refused[ping]) / seen[ping]; }
};

Refusals refusals_30_200(methods::Method method, sim::Arena arena,
                         methods::HitRule rule = methods::HitRule::kPresent,
                         int rewind_limit_ticks = 0) {
    Refusals result;
    for (const bool swapped : {false, true}) {
        methods::Settings settings = duel(method, arena);
        settings.buffer_ticks = 2;
        settings.interpolation_ticks = 3;
        settings.hit_rule = rule;
        settings.rewind_limit_ticks = rewind_limit_ticks;
        const methods::PlayerConditions conditions =
            swapped ? methods::PlayerConditions{round_trip(200), round_trip(30)}
                    : methods::PlayerConditions{round_trip(30), round_trip(200)};
        methods::Session game(conditions, 1, settings);
        play_duel(game, 1);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const int ping = (player == 1) != swapped ? 1 : 0;
            result.seen[ping] += game.metrics(player).shots_seen_hit;
            result.refused[ping] += game.metrics(player).seen_refused;
        }
    }
    return result;
}

}  // namespace

TEST_CASE("without compensation, the high-ping shooter is refused more of what they saw") {
    // Naive shows both players in the past and judges shots on the server's
    // present: the older the past a shooter sees, the more of the hits their
    // screen showed are refused. On kPeek the roles swap every round, so both
    // pings get shots. (On kCrossing a 200 ms shooter never hits the runner,
    // the match stays in its first round and the 30 ms player barely shoots.)
    const Refusals peek = refusals_30_200(methods::Method::kNaive, sim::Arena::kPeek);
    MESSAGE("naive, peek: refused ", peek.refused[0], "/", peek.seen[0], " at 30 ms, ",
            peek.refused[1], "/", peek.seen[1], " at 200 ms");
    REQUIRE(peek.seen[0] > 0);
    REQUIRE(peek.seen[1] > 0);
    CHECK(peek.share(1) > peek.share(0));
}

TEST_CASE("with prediction, a high-ping shooter is refused when the target is still moving") {
    // Prediction shows the opponent in the past too, but a target standing
    // still is where it was shown. The crossing runner is hit mid-run: the
    // 200 ms shooter's seen hits are refused. On kPeek the peeker wins every
    // round whatever the ping, so the 200 ms player's seen hits are shots at
    // the holder, who stands still: they are given.
    const Refusals crossing =
        refusals_30_200(methods::Method::kPrediction, sim::Arena::kCrossing);
    const Refusals peek = refusals_30_200(methods::Method::kPrediction, sim::Arena::kPeek);
    MESSAGE("prediction, 200 ms: refused ", crossing.refused[1], "/", crossing.seen[1],
            " on crossing, ", peek.refused[1], "/", peek.seen[1], " on peek");
    REQUIRE(crossing.seen[1] > 0);
    REQUIRE(peek.seen[1] > 0);
    CHECK(crossing.share(1) > 0.9);
    CHECK(peek.share(1) < 0.1);
}

TEST_CASE("rewind gives the high-ping shooter the moving target they saw") {
    // The same duels as above, on kCrossing, with the server rewinding up to
    // 500 ms (30 ticks). The depth needed is about the round trip (12 ticks),
    // the server buffer (2) and the interpolation (3), plus jitter.
    const Refusals present =
        refusals_30_200(methods::Method::kPrediction, sim::Arena::kCrossing);
    const Refusals rewind = refusals_30_200(methods::Method::kPrediction, sim::Arena::kCrossing,
                                            methods::HitRule::kRewind, 30);
    MESSAGE("prediction, crossing, 200 ms: refused ", present.refused[1], "/", present.seen[1],
            " under present, ", rewind.refused[1], "/", rewind.seen[1], " under rewind");
    REQUIRE(rewind.seen[1] > 0);
    CHECK(present.share(1) > 0.9);
    CHECK(rewind.share(1) < 0.1);
}

TEST_CASE("rewind looks no further back than its limit, and not at all on a perfect network") {
    for (const sim::Arena arena : kDuelArenas) {
        CAPTURE(static_cast<int>(arena));
        methods::Settings settings = duel(methods::Method::kPrediction, arena);
        settings.hit_rule = methods::HitRule::kRewind;
        methods::Session perfect(net::Conditions{}, 1, settings);
        play_duel(perfect, 1);

        settings.buffer_ticks = 2;
        settings.interpolation_ticks = 3;
        settings.rewind_limit_ticks = 30;
        methods::Session late(methods::PlayerConditions{round_trip(30), round_trip(200)}, 1,
                              settings);
        play_duel(late, 1);
        int rewound = 0;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CHECK(perfect.metrics(player).shots_rewound == 0);
            CHECK(perfect.server_metrics(player).dropped_shots == 0);
            const methods::PlayerMetrics& metrics = late.metrics(player);
            CHECK(metrics.rewind_ticks.size() == static_cast<std::size_t>(metrics.shots_rewound));
            for (const int ticks : metrics.rewind_ticks) {
                CHECK(ticks >= 1);
                CHECK(ticks <= 30);
            }
            rewound += metrics.shots_rewound;
        }
        CHECK(rewound > 0);
    }
}

namespace {

// Prediction at 30/200 ms, with the project's 5% loss and 10 ms jitter.
methods::Session lossy_30_200(sim::Arena arena, methods::HitRule rule, std::uint64_t seed) {
    methods::Settings settings = duel(methods::Method::kPrediction, arena);
    settings.buffer_ticks = 2;
    settings.interpolation_ticks = 3;
    settings.hit_rule = rule;
    settings.rewind_limit_ticks = 60;
    net::Conditions low = round_trip(30);
    net::Conditions high = round_trip(200);
    low.loss_percent = high.loss_percent = 5;
    low.jitter = high.jitter = std::chrono::microseconds(10'000);
    return methods::Session(methods::PlayerConditions{low, high}, seed, settings);
}

}  // namespace

TEST_CASE("a predicted screen never runs more than one round ahead of the server") {
    // A client learns of a new round for its own circle while still showing
    // the opponent in the old one, often where it respawns. It used to play
    // shots at that ghost, predict a win, then another, and show itself up to
    // three rounds ahead of the server, while the server refused every shot.
    for (const methods::HitRule rule : {methods::HitRule::kPresent, methods::HitRule::kRewind}) {
        for (std::uint64_t seed = 1; seed <= 4; ++seed) {
            CAPTURE(static_cast<int>(rule));
            CAPTURE(seed);
            methods::Session game = lossy_30_200(sim::Arena::kPeek, rule, seed);
            bots::Duelist bots(seed);
            int worst = 0;
            while (!sim::match_over(game.true_state())) {
                game.tick(bots.next({&game.screen(0), &game.screen(1)}));
                for (int player = 0; player < sim::kPlayerCount; ++player) {
                    worst = std::max(worst, game.view(player).own_round - game.true_state().round);
                }
            }
            CHECK(worst <= 1);
        }
    }
}

TEST_CASE("each refusal has one cause, and on the crossing it is where the runner was") {
    for (const sim::Arena arena : kDuelArenas) {
        for (const methods::HitRule rule :
             {methods::HitRule::kPresent, methods::HitRule::kRewind}) {
            CAPTURE(static_cast<int>(arena));
            CAPTURE(static_cast<int>(rule));
            methods::Session game = lossy_30_200(arena, rule, 1);
            play_duel(game, 1);
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const methods::PlayerMetrics& metrics = game.metrics(player);
                const std::array<int, 4>& causes = metrics.refused_by_cause;
                CHECK(causes[0] + causes[1] + causes[2] + causes[3] == metrics.seen_refused);
                if (arena == sim::Arena::kCrossing && rule == methods::HitRule::kPresent &&
                    player == 1) {
                    // The 200 ms shooter aims where their screen shows the
                    // runner; the server has them further on.
                    CHECK(metrics.seen_refused > 10);
                    CHECK(causes[methods::kTargetElsewhere] == metrics.seen_refused);
                }
            }
        }
    }
}

TEST_CASE("under claim, the server gives exactly the hits the screens showed, trades aside") {
    for (const sim::Arena arena : kDuelArenas) {
        for (std::uint64_t seed = 1; seed <= 2; ++seed) {
            CAPTURE(static_cast<int>(arena));
            CAPTURE(seed);
            methods::Session game = lossy_30_200(arena, methods::HitRule::kClaim, seed);
            bots::Duelist bots(seed);
            while (!sim::match_over(game.true_state())) {
                game.tick(bots.next({&game.screen(0), &game.screen(1)}));
            }
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const methods::PlayerMetrics& metrics = game.metrics(player);
                const methods::ServerMetrics& server = game.server_metrics(player);
                CHECK(metrics.unseen_given == 0);
                // A seen hit is refused only for a reason the server counts.
                int refused = 0;
                for (const int count : server.claims_refused) {
                    refused += count;
                }
                CHECK(metrics.seen_refused <= refused);
                // Each point is a shot that hit, or a trade.
                CHECK(game.true_state().players[player].score == metrics.shots_hit + server.trades);
            }
        }
    }
}
