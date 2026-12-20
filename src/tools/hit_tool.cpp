// Plays duels between bots with instant shots and prints, as CSV, one line
// per player: their shots and how the real game judged them against what
// their screen showed, the hits they took behind cover, and the rounds they
// won by role. Each player can have their own network: --rtt 30,200.
//
// With --grid, plays every method (prediction judging on the server's
// present), the arenas peek, crossing and walls, the round trip pairs 30/30,
// 30/100, 30/200, 100/200 and 30/300 ms, each also with the seats swapped,
// losses of 0 and 5%, seeds 1 to 8. Player 0, whose round trip comes first,
// moves in the first round of a duel, and roles only swap on a hit: without
// the swap, a high-ping holder who never hits would keep the low-ping player
// running for the whole match, and the low-ping player would never shoot.
//
// With --sweep, plays prediction under the rule present, then rewind with the
// limit at 0, 50, 100, 150, 200, 300, 500, 800 and 1,000 ms, at the round trip
// pairs 30/200 and 100/200 both ways round, the arenas peek, crossing and
// walls, 5% loss, seeds 1 to 8. Its rows add the rule's columns to those of
// --grid.
//
// With --rules, plays naive; prediction under present, rewind at 200 and
// 1,000 ms, claim, threshold and per_shot (both rewinding up to 1,000 ms, so
// that only their own test cuts); and rollback. At the round trip pairs 30/30,
// 30/200 and 100/200, the last two both ways round, the arenas peek, crossing
// and walls, 5% loss, seeds 1 to 8. With --trades, plays claim with the trade
// window at 0, 75, 150, 300 and 800 ms, at 30/200 both ways round, the same
// arenas, loss and seeds. Their rows, and those of a single match, add to
// --sweep's columns the measured round trip and what each rule's server did.
//
// With --hits, plays one match and prints its events instead, one line each,
// in tick order: every judged shot that was seen on target or hit
// (kind "shot", player = shooter), and every hit a player's screen showed
// (kind "taken", player = target), with whether they were behind cover.
// Rounds tie a shot to the hit it caused. Used to find a disputed shot.
//
// The weapon is always the instant shot: slow bullets have no shot to judge.
// The bots draw their reaction times and aim errors from the match seed.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "bots/duelist.hpp"
#include "cli/options.hpp"
#include "methods/session.hpp"
#include "sim/sim.hpp"

namespace {

// Enough for the last packets to arrive once the match is over.
constexpr int kDrainTicks = 120;

constexpr const char* kArenaNames[] = {"open", "walls", "peek", "crossing"};
static_assert(std::size(kArenaNames) == sim::kArenaCount);

double round_trip_ms(const net::Conditions& conditions) {
    return static_cast<double>(conditions.latency.count()) * 2.0 / 1000.0;
}

double tick_ms(double ticks) {
    return ticks * 1000.0 / sim::kTicksPerSecond;
}

const char* rule_name(methods::HitRule rule) {
    return rule == methods::HitRule::kRewind      ? "rewind"
           : rule == methods::HitRule::kClaim     ? "claim"
           : rule == methods::HitRule::kThreshold ? "threshold"
           : rule == methods::HitRule::kPerShot   ? "per_shot"
                                                  : "present";
}

// Median and maximum, in ms, of a list of ticks; 0 if empty.
std::array<double, 2> median_and_max_ms(std::vector<int> ticks) {
    if (ticks.empty()) {
        return {0.0, 0.0};
    }
    std::ranges::sort(ticks);
    return {tick_ms(ticks[(ticks.size() - 1) / 2]), tick_ms(ticks.back())};
}

// Which columns a row has: --grid's, --sweep's, or all.
enum class Columns { kGrid, kRule, kAll };

methods::Settings duel_settings(const cli::Options& options) {
    methods::Settings settings = options.settings;
    settings.rules.weapon = sim::Weapon::kHitscan;
    return settings;
}

// Plays the match to its end, then lets the last packets arrive.
void play_match(methods::Session& game, std::uint64_t seed) {
    bots::Duelist bots(seed);
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next({&game.screen(0), &game.screen(1)}));
    }
    for (int i = 0; i < kDrainTicks; ++i) {
        game.tick({});
    }
}

void print_events(const cli::Options& options) {
    methods::Session game(options.conditions, options.seed, duel_settings(options));
    play_match(game, options.seed);
    struct Row {
        std::uint32_t tick;
        std::string text;
    };
    std::vector<Row> rows;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& m = game.metrics(player);
        const int rtt = static_cast<int>(round_trip_ms(options.conditions[player]));
        for (const auto& shot : m.shot_events) {
            rows.push_back({shot.judged_tick,
                            "shot," + std::to_string(player) + "," + std::to_string(rtt) + "," +
                                std::to_string(shot.round) + "," + std::to_string(shot.pressed_tick) +
                                "," + std::to_string(shot.judged_tick) + "," +
                                std::to_string(shot.seen ? 1 : 0) + "," +
                                std::to_string(shot.hit ? 1 : 0) + ",,"});
        }
        for (const auto& hit : m.hit_taken_events) {
            rows.push_back({hit.tick, "taken," + std::to_string(player) + "," + std::to_string(rtt) +
                                          "," + std::to_string(hit.round) + ",," +
                                          std::to_string(hit.tick) + ",,," +
                                          std::to_string(hit.behind_cover ? 1 : 0) + "," +
                                          std::to_string(static_cast<int>(tick_ms(hit.hidden_ticks)))});
        }
    }
    std::ranges::stable_sort(rows, {}, &Row::tick);
    std::printf("kind,player,rtt_ms,round,pressed_tick,tick,seen,hit,behind_cover,hidden_ms\n");
    for (const Row& row : rows) {
        std::printf("%s\n", row.text.c_str());
    }
}

void play(const cli::Options& options, Columns columns) {
    const methods::Settings settings = duel_settings(options);
    methods::Session game(options.conditions, options.seed, settings);
    play_match(game, options.seed);

    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& m = game.metrics(player);
        const auto [cover_median, cover_max] = median_and_max_ms(m.cover_ticks);
        std::printf("%s,%s,%.0f,%.0f,%d,%llu,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.0f,%.0f,%d,%d,%d,%d,%d",
                    methods::name(settings.method), kArenaNames[static_cast<int>(settings.rules.arena)],
                    round_trip_ms(options.conditions[player]),
                    round_trip_ms(options.conditions[1 - player]),
                    options.conditions[player].loss_percent,
                    static_cast<unsigned long long>(options.seed), player, m.shots, m.shots_hit,
                    m.shots_seen_hit, m.seen_refused, m.unseen_given, m.shots_unjudged,
                    m.hits_taken, m.hits_behind_cover, cover_median, cover_max, m.rounds[0],
                    m.rounds_won[0], m.rounds[1], m.rounds_won[1],
                    game.true_state().players[player].score);
        const methods::HitRule rule = settings.hit_rule;
        if (columns != Columns::kGrid) {
            const auto [rewind_median, rewind_max] = median_and_max_ms(m.rewind_ticks);
            const bool rewind = rule == methods::HitRule::kRewind ||
                                rule == methods::HitRule::kThreshold ||
                                rule == methods::HitRule::kPerShot;
            std::printf(",%s,%s,%d,%.0f,%.0f,%d", rule_name(settings.hit_rule),
                        rewind ? std::to_string(static_cast<int>(
                                     tick_ms(settings.rewind_limit_ticks))).c_str()
                               : "",
                        m.shots_rewound, rewind_median, rewind_max,
                        game.server_metrics(player).dropped_shots);
        }
        if (columns == Columns::kAll) {
            const methods::ServerMetrics& server = game.server_metrics(player);
            const auto [round_trip, round_trip_max] = median_and_max_ms(server.round_trips);
            std::vector<int> gaps = server.claim_gaps;
            std::ranges::sort(gaps);
            const bool claim = rule == methods::HitRule::kClaim;
            const auto ms = [](int ticks) { return std::to_string(static_cast<int>(tick_ms(ticks))); };
            std::printf(",%s,%s,%d,%d,%d,%d,%d,%d,%d,%s",
                        server.round_trips.empty() ? "" : std::to_string(static_cast<int>(round_trip)).c_str(),
                        rule == methods::HitRule::kThreshold ? ms(settings.rewind_threshold_ticks).c_str() : "",
                        server.shots_cover_refused, server.claims_refused[methods::kTooOld],
                        server.claims_refused[methods::kTooFar],
                        server.claims_refused[methods::kBlocked], server.trades,
                        gaps.empty() ? 0 : gaps[(gaps.size() - 1) / 2], gaps.empty() ? 0 : gaps.back(),
                        claim ? ms(settings.claim.trade_window_ticks).c_str() : "");
        }
        std::printf("\n");
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    const std::string_view mode = arguments.empty() ? "" : arguments[0];
    const bool grid = mode == "--grid";
    const bool sweep = mode == "--sweep";
    const bool rules = mode == "--rules";
    const bool trades = mode == "--trades";
    const bool hits = mode == "--hits";
    if (grid || sweep || rules || trades || hits) {
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!options) {
        std::fprintf(stderr,
                     "usage: latency_hit_tool [--grid | --sweep | --rules | --trades | --hits] [options]\n"
                     "  always with instant shots (--weapon is ignored)\n"
                     "  --grid  every method, the arenas peek, crossing and walls, five round\n"
                     "          trip pairs both ways round, losses of 0 and 5%%, seeds 1 to 8 (--method,\n"
                     "          --arena, --rtt, --loss and --seed are then ignored)\n"
                     "  --sweep prediction, present then rewind from 0 to 1,000 ms, 30/200 and\n"
                     "          100/200 both ways round, peek, crossing and walls, 5%% loss,\n"
                     "          seeds 1 to 8 (the same options are then ignored)\n"
                     "  --rules every method and hit rule, 30/30, 30/200 and 100/200 both ways\n"
                     "          round, peek, crossing and walls, 5%% loss, seeds 1 to 8\n"
                     "  --trades claim with trade windows from 0 to 800 ms, 30/200 both ways\n"
                     "          round, peek, crossing and walls, 5%% loss, seeds 1 to 8\n"
                     "  --hits  one match: its shots and hits taken, one line each\n%s",
                     cli::kUsage);
        return 2;
    }
    if (hits) {
        print_events(*options);
        return 0;
    }

    std::printf("method,arena,rtt_ms,opp_rtt_ms,loss_percent,seed,player,shots,shots_hit,"
                "shots_seen_hit,seen_refused,unseen_given,shots_unjudged,hits_taken,"
                "hits_behind_cover,cover_median_ms,cover_max_ms,rounds_moving,won_moving,"
                "rounds_holding,won_holding,score%s%s\n",
                grid ? ""
                     : ",hit_rule,rewind_limit_ms,shots_rewound,rewind_median_ms,rewind_max_ms,"
                       "shots_dropped",
                grid || sweep ? ""
                              : ",rtt_measured_ms,threshold_ms,shots_cover_refused,claims_too_old,"
                                "claims_too_far,claims_blocked,trades,claim_gap_median_px,"
                                "claim_gap_max_px,trade_window_ms");
    constexpr sim::Arena kDuelArenas[] = {sim::Arena::kPeek, sim::Arena::kCrossing,
                                          sim::Arena::kWalls};
    // One cell of --rules or --trades: 5% loss for both players.
    const auto cell_of = [&](methods::Method method, sim::Arena arena, std::array<int, 2> pair,
                             std::uint64_t seed) {
        cli::Options cell = *options;
        cell.settings.method = method;
        cell.settings.rules.arena = arena;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            cell.conditions[player].loss_percent = 5;
            cell.conditions[player].latency = std::chrono::microseconds(pair[player] * 500);
        }
        cell.seed = seed;
        return cell;
    };
    if (rules) {
        struct Rule {
            methods::Method method;
            methods::HitRule rule;
            int limit_ms;
        };
        using methods::HitRule;
        using methods::Method;
        constexpr Rule kRules[] = {
            {Method::kNaive, HitRule::kPresent, 0},
            {Method::kPrediction, HitRule::kPresent, 0},
            {Method::kPrediction, HitRule::kRewind, 200},
            {Method::kPrediction, HitRule::kRewind, 1'000},
            {Method::kPrediction, HitRule::kClaim, 0},
            {Method::kPrediction, HitRule::kThreshold, 1'000},
            {Method::kPrediction, HitRule::kPerShot, 1'000},
            {Method::kRollback, HitRule::kPresent, 0},
        };
        constexpr std::array<int, 2> kRoundTrips[] = {
            {30, 30}, {30, 200}, {200, 30}, {100, 200}, {200, 100}};
        for (const sim::Arena arena : kDuelArenas) {
            for (const auto& pair : kRoundTrips) {
                for (const Rule& rule : kRules) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = cell_of(rule.method, arena, pair, seed);
                        cell.settings.hit_rule = rule.rule;
                        cell.settings.rewind_limit_ticks = rule.limit_ms * sim::kTicksPerSecond / 1000;
                        play(cell, Columns::kAll);
                    }
                }
            }
        }
        return 0;
    }
    if (trades) {
        constexpr std::array<int, 2> kRoundTrips[] = {{30, 200}, {200, 30}};
        constexpr int kWindows[] = {0, 75, 150, 300, 800};
        for (const sim::Arena arena : kDuelArenas) {
            for (const auto& pair : kRoundTrips) {
                for (const int window : kWindows) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = cell_of(methods::Method::kPrediction, arena, pair, seed);
                        cell.settings.hit_rule = methods::HitRule::kClaim;
                        cell.settings.claim.trade_window_ticks = window * sim::kTicksPerSecond / 1000;
                        play(cell, Columns::kAll);
                    }
                }
            }
        }
        return 0;
    }
    if (sweep) {
        constexpr sim::Arena kArenas[] = {sim::Arena::kPeek, sim::Arena::kCrossing,
                                          sim::Arena::kWalls};
        constexpr std::array<int, 2> kRoundTrips[] = {{30, 200}, {200, 30}, {100, 200}, {200, 100}};
        // -1: the rule present.
        constexpr int kLimits[] = {-1, 0, 50, 100, 150, 200, 300, 500, 800, 1'000};
        for (const sim::Arena arena : kArenas) {
            for (const auto& pair : kRoundTrips) {
                for (const int limit : kLimits) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = *options;
                        cell.settings.method = methods::Method::kPrediction;
                        cell.settings.rules.arena = arena;
                        cell.settings.hit_rule =
                            limit < 0 ? methods::HitRule::kPresent : methods::HitRule::kRewind;
                        cell.settings.rewind_limit_ticks =
                            limit < 0 ? 0 : limit * sim::kTicksPerSecond / 1000;
                        for (int player = 0; player < sim::kPlayerCount; ++player) {
                            cell.conditions[player].loss_percent = 5;
                            cell.conditions[player].latency =
                                std::chrono::microseconds(pair[player] * 500);
                        }
                        cell.seed = seed;
                        play(cell, Columns::kRule);
                    }
                }
            }
        }
        return 0;
    }
    if (!grid) {
        play(*options, Columns::kAll);
        return 0;
    }
    constexpr methods::Method kMethods[] = {methods::Method::kNaive, methods::Method::kPrediction,
                                            methods::Method::kRollback};
    constexpr sim::Arena kArenas[] = {sim::Arena::kPeek, sim::Arena::kCrossing, sim::Arena::kWalls};
    constexpr std::array<int, 2> kRoundTrips[] = {{30, 30},   {30, 100},  {100, 30},
                                                  {30, 200},  {200, 30},  {100, 200},
                                                  {200, 100}, {30, 300},  {300, 30}};
    constexpr int kLosses[] = {0, 5};
    for (const methods::Method method : kMethods) {
        for (const sim::Arena arena : kArenas) {
            for (const int loss : kLosses) {
                for (const auto& pair : kRoundTrips) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = *options;
                        cell.settings.method = method;
                        cell.settings.rules.arena = arena;
                        for (int player = 0; player < sim::kPlayerCount; ++player) {
                            cell.conditions[player].loss_percent = loss;
                            cell.conditions[player].latency =
                                std::chrono::microseconds(pair[player] * 500);
                        }
                        cell.seed = seed;
                        play(cell, Columns::kGrid);
                    }
                }
            }
        }
    }
    return 0;
}
