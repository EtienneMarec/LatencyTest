#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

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

namespace {

// The median of a list, the upper middle one; -1 if empty.
int median(std::vector<int> values) {
    if (values.empty()) {
        return -1;
    }
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

}  // namespace

TEST_CASE("the server measures each player's round trip, in ticks") {
    // A state sent at tick T arrives half a round trip later; the keys that
    // say so leave at the client's next tick and take the other half. At
    // 100 ms (6 ticks) the measure is 6, or 7 when a tick boundary falls
    // between.
    const std::array<std::array<int, 2>, 3> pairs{{{0, 100}, {30, 200}, {100, 300}}};
    for (const methods::Method method : {methods::Method::kNaive, methods::Method::kPrediction}) {
        for (const std::array<int, 2>& pair : pairs) {
            const std::string method_name(methods::name(method));
            CAPTURE(method_name);
            CAPTURE(pair[0]);
            CAPTURE(pair[1]);
            methods::Session game(
                methods::PlayerConditions{round_trip(pair[0]), round_trip(pair[1])}, 1,
                duel(method, sim::Arena::kPeek));
            for (int i = 0; i < 240; ++i) {
                game.tick({});
            }
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const std::vector<int>& measured = game.server_metrics(player).round_trips;
                const int ticks = pair[player] * sim::kTicksPerSecond / 1000;
                MESSAGE(method_name, " ", pair[player], " ms: median ", median(measured),
                        " ticks, from ", *std::min_element(measured.begin(), measured.end()),
                        " to ", *std::max_element(measured.begin(), measured.end()));
                CHECK(measured.size() > 200);
                CHECK(median(measured) >= ticks);
                CHECK(median(measured) <= ticks + 1);
            }
        }
    }
}

TEST_CASE("at the target conditions, the measured round trip stays on the round trip") {
    // 150 ms (9 ticks), 10 ms of jitter each way, 5% loss, 1% copies and 1%
    // held back 50 ms: the median ignores the late ones.
    net::Conditions target = round_trip(150);
    target.jitter = std::chrono::microseconds(10'000);
    target.loss_percent = 5;
    target.duplicate_percent = 1;
    target.reorder_percent = 1;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        CAPTURE(seed);
        methods::Session game(target, seed, duel(methods::Method::kPrediction, sim::Arena::kPeek));
        for (int i = 0; i < 600; ++i) {
            game.tick({});
        }
        const std::vector<int>& measured = game.server_metrics(0).round_trips;
        MESSAGE("seed ", seed, ": ", measured.size(), " measures, median ", median(measured),
                ", from ", *std::min_element(measured.begin(), measured.end()), " to ",
                *std::max_element(measured.begin(), measured.end()));
        CHECK(median(measured) >= 9);
        CHECK(median(measured) <= 10);
    }
}

TEST_CASE("under threshold, the 30 ms player is compensated and the 200 ms player is not") {
    // The 140 ms threshold sits between the two measured round trips. The
    // decision is per player: the 200 ms player's shots are never rewound,
    // even those a 200 ms rewind limit would cover.
    for (const sim::Arena arena : kDuelArenas) {
        CAPTURE(static_cast<int>(arena));
        std::array<int, 2> shots{};
        std::array<int, 2> rewound{};
        for (const bool swapped : {false, true}) {
            methods::Settings settings = duel(methods::Method::kPrediction, arena);
            settings.buffer_ticks = 2;
            settings.interpolation_ticks = 3;
            settings.hit_rule = methods::HitRule::kThreshold;
            settings.rewind_limit_ticks = 30;
            const methods::PlayerConditions conditions =
                swapped ? methods::PlayerConditions{round_trip(200), round_trip(30)}
                        : methods::PlayerConditions{round_trip(30), round_trip(200)};
            methods::Session game(conditions, 1, settings);
            play_duel(game, 1);
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const int ping = (player == 1) != swapped ? 1 : 0;
                shots[ping] += game.metrics(player).shots;
                rewound[ping] += game.metrics(player).shots_rewound;
            }
        }
        MESSAGE("rewound ", rewound[0], "/", shots[0], " at 30 ms, ", rewound[1], "/", shots[1],
                " at 200 ms");
        CHECK(rewound[0] > 0);
        CHECK(shots[1] > 0);
        CHECK(rewound[1] == 0);
    }
}

TEST_CASE("per_shot refuses the rewound hits on a target already behind cover") {
    // Step 10: with a 1,000 ms rewind, every hit on the crossing runner lands
    // behind cover on their own screen. per_shot sends those shots back to
    // the present, where the runner has gone: the hits behind cover go, and
    // the 200 ms holder's seen hits are refused again.
    for (const sim::Arena arena : kDuelArenas) {
        CAPTURE(static_cast<int>(arena));
        std::array<std::array<int, 2>, 2> cover{};    // [rule][ping]: hits taken behind cover.
        std::array<std::array<int, 2>, 2> refused{};  // [rule][ping]: seen hits refused.
        std::array<std::array<int, 2>, 2> seen{};
        std::array<int, 2> cover_refused{};           // [ping], under per_shot.
        for (const int rule : {0, 1}) {
            for (const bool swapped : {false, true}) {
                methods::Settings settings = duel(methods::Method::kPrediction, arena);
                settings.buffer_ticks = 2;
                settings.interpolation_ticks = 3;
                settings.hit_rule = rule == 0 ? methods::HitRule::kRewind : methods::HitRule::kPerShot;
                settings.rewind_limit_ticks = 60;
                const methods::PlayerConditions conditions =
                    swapped ? methods::PlayerConditions{round_trip(200), round_trip(30)}
                            : methods::PlayerConditions{round_trip(30), round_trip(200)};
                methods::Session game(conditions, 1, settings);
                play_duel(game, 1);
                for (int player = 0; player < sim::kPlayerCount; ++player) {
                    const int ping = (player == 1) != swapped ? 1 : 0;
                    const methods::PlayerMetrics& metrics = game.metrics(player);
                    cover[rule][ping] += metrics.hits_behind_cover;
                    refused[rule][ping] += metrics.seen_refused;
                    seen[rule][ping] += metrics.shots_seen_hit;
                    if (rule == 1) {
                        cover_refused[ping] += game.server_metrics(player).shots_cover_refused;
                    }
                }
            }
        }
        MESSAGE("hits taken behind cover at 30 / 200 ms: rewind ", cover[0][0], " / ", cover[0][1],
                ", per_shot ", cover[1][0], " / ", cover[1][1], "; seen hits refused: rewind ",
                refused[0][0], "/", seen[0][0], " / ", refused[0][1], "/", seen[0][1],
                ", per_shot ", refused[1][0], "/", seen[1][0], " / ", refused[1][1], "/",
                seen[1][1], "; sent back to the present: ", cover_refused[0], " / ",
                cover_refused[1]);
        CHECK(cover[1][0] + cover[1][1] <= cover[0][0] + cover[0][1]);
        if (arena == sim::Arena::kCrossing) {
            CHECK(cover[0][0] + cover[0][1] > 0);
            CHECK(cover[1][0] + cover[1][1] < cover[0][0] + cover[0][1]);
            CHECK(cover_refused[1] > 0);
        }
    }
}

TEST_CASE("the event lists hold the same shots and hits as the counters") {
    // latency_hit_tool --hits prints these lists to find a disputed shot:
    // they must say what the counters say, shot by shot.
    for (const methods::Method method : kMethods) {
        for (const sim::Arena arena : kDuelArenas) {
            const std::string method_name(methods::name(method));
            CAPTURE(method_name);
            CAPTURE(static_cast<int>(arena));
            methods::Settings settings = duel(method, arena);
            settings.hit_rule = methods::HitRule::kRewind;
            settings.rewind_limit_ticks = 60;
            net::Conditions low = round_trip(30);
            net::Conditions high = round_trip(200);
            low.loss_percent = high.loss_percent = 5;
            methods::Session game(methods::PlayerConditions{low, high}, 1, settings);
            play_duel(game, 1);
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                CAPTURE(player);
                const methods::PlayerMetrics& m = game.metrics(player);
                int seen = 0;
                int refused = 0;
                int given = 0;
                for (const auto& shot : m.shot_events) {
                    seen += shot.seen ? 1 : 0;
                    refused += shot.seen && !shot.hit ? 1 : 0;
                    given += !shot.seen && shot.hit ? 1 : 0;
                    CHECK(shot.pressed_tick <= shot.judged_tick);
                }
                CHECK(seen == m.shots_seen_hit);
                CHECK(refused == m.seen_refused);
                CHECK(given == m.unseen_given);
                std::vector<int> hidden;
                for (const auto& hit : m.hit_taken_events) {
                    if (hit.behind_cover) {
                        hidden.push_back(hit.hidden_ticks);
                    }
                }
                CHECK(m.hit_taken_events.size() == static_cast<std::size_t>(m.hits_taken));
                CHECK(hidden == m.cover_ticks);
            }
        }
    }
}

TEST_CASE("on a perfect network, each hit a screen shows comes from a shot of that round") {
    for (const methods::Method method : kMethods) {
        for (const sim::Arena arena : kDuelArenas) {
            const std::string method_name(methods::name(method));
            CAPTURE(method_name);
            CAPTURE(static_cast<int>(arena));
            methods::Session game(net::Conditions{}, 1, duel(method, arena));
            play_duel(game, 1);
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const methods::PlayerMetrics& target = game.metrics(player);
                const methods::PlayerMetrics& shooter = game.metrics(1 - player);
                REQUIRE(!target.hit_taken_events.empty());
                for (const auto& hit : target.hit_taken_events) {
                    CAPTURE(hit.round);
                    CHECK(!hit.behind_cover);
                    const bool found =
                        std::ranges::any_of(shooter.shot_events, [&](const auto& shot) {
                            return shot.hit && shot.round == hit.round && shot.judged_tick <= hit.tick;
                        });
                    CHECK(found);
                }
            }
        }
    }
}

namespace {

// For each round of `peek` where both screens saw the other: the holder's
// first sight minus the peeker's, in ticks. Also counts the rounds where one
// screen never did.
struct PeekAdvantages {
    std::vector<int> ticks;
    int one_never_saw = 0;
};

const methods::PlayerMetrics::SightEvent* sight_in(const methods::PlayerMetrics& metrics,
                                                    std::uint16_t round) {
    for (const auto& event : metrics.sight_events) {
        if (event.round == round) {
            return &event;
        }
    }
    return nullptr;
}

PeekAdvantages peek_advantages(const methods::Session& game) {
    PeekAdvantages result;
    const std::uint16_t rounds = game.true_state().round;
    for (std::uint16_t round = 0; round < rounds; ++round) {
        const int peeker = sim::mover(sim::Arena::kPeek, round);
        const auto* seen_by_peeker = sight_in(game.metrics(peeker), round);
        const auto* seen_by_holder = sight_in(game.metrics(1 - peeker), round);
        if (seen_by_peeker == nullptr || seen_by_holder == nullptr) {
            ++result.one_never_saw;
            continue;
        }
        result.ticks.push_back(static_cast<int>(seen_by_holder->tick) -
                               static_cast<int>(seen_by_peeker->tick));
    }
    return result;
}

}  // namespace

TEST_CASE("each screen records at most one first sight per round, in duel arenas only") {
    for (const methods::Method method : kMethods) {
        for (const sim::Arena arena : kDuelArenas) {
            const std::string method_name(methods::name(method));
            CAPTURE(method_name);
            CAPTURE(static_cast<int>(arena));
            methods::Session game(round_trip(200), 1, duel(method, arena));
            play_duel(game, 1);
            const bool duel_arena = arena != sim::Arena::kWalls;
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const auto& events = game.metrics(player).sight_events;
                CHECK(events.empty() == !duel_arena);
                for (std::size_t i = 1; i < events.size(); ++i) {
                    CHECK(events[i - 1].round < events[i].round);
                    CHECK(events[i - 1].tick < events[i].tick);
                }
            }
            CHECK(game.true_sights().empty() == !duel_arena);
        }
    }
}

TEST_CASE("with rollback on a perfect network, both screens see each other when the game does") {
    for (const int delay : {0, 2}) {
        CAPTURE(delay);
        methods::Settings settings = duel(methods::Method::kRollback, sim::Arena::kPeek);
        settings.input_delay_ticks = delay;
        methods::Session game(net::Conditions{}, 1, settings);
        play_duel(game, 1);
        const PeekAdvantages advantages = peek_advantages(game);
        REQUIRE(advantages.ticks.size() > 50);
        for (const int ticks : advantages.ticks) {
            CHECK(ticks == 0);
        }
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            for (const auto& event : game.metrics(player).sight_events) {
                const auto truth = std::ranges::find(game.true_sights(), event.round,
                                                     &methods::PlayerMetrics::SightEvent::round);
                REQUIRE(truth != game.true_sights().end());
                CHECK(truth->tick == event.tick);
            }
        }
    }
}

TEST_CASE("with naive on a perfect network, both screens show the same moment") {
    methods::Session game(net::Conditions{}, 1, duel(methods::Method::kNaive, sim::Arena::kPeek));
    play_duel(game, 1);
    const PeekAdvantages advantages = peek_advantages(game);
    REQUIRE(advantages.ticks.size() > 50);
    for (const int ticks : advantages.ticks) {
        CHECK(ticks == 0);
    }
}

TEST_CASE("with prediction on a perfect network, buffer and interpolation each add a tick") {
    // With neither, the holder's screen shows the peeker's move at the tick
    // the peeker's own screen does: on a perfect network nothing else delays it.
    for (const auto [buffer, interpolation] : {std::pair{0, 0}, {2, 0}, {0, 3}, {2, 3}}) {
        CAPTURE(buffer);
        CAPTURE(interpolation);
        methods::Settings settings = duel(methods::Method::kPrediction, sim::Arena::kPeek);
        settings.buffer_ticks = buffer;
        settings.interpolation_ticks = interpolation;
        methods::Session game(net::Conditions{}, 1, settings);
        play_duel(game, 1);
        const PeekAdvantages advantages = peek_advantages(game);
        REQUIRE(advantages.ticks.size() > 50);
        for (const int ticks : advantages.ticks) {
            CHECK(ticks == buffer + interpolation);
        }
    }
}
