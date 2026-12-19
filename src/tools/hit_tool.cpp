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
// The weapon is always the instant shot: slow bullets have no shot to judge.
// The bots draw their reaction times and aim errors from the match seed.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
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

void play(const cli::Options& options) {
    methods::Settings settings = options.settings;
    settings.rules.weapon = sim::Weapon::kHitscan;
    methods::Session game(options.conditions, options.seed, settings);
    bots::Duelist bots(options.seed);
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next({&game.screen(0), &game.screen(1)}));
    }
    for (int i = 0; i < kDrainTicks; ++i) {
        game.tick({});
    }

    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& m = game.metrics(player);
        std::vector<int> cover = m.cover_ticks;
        std::ranges::sort(cover);
        const double cover_median =
            cover.empty() ? 0.0 : tick_ms(cover[(cover.size() - 1) / 2]);
        const double cover_max = cover.empty() ? 0.0 : tick_ms(cover.back());
        std::printf("%s,%s,%.0f,%.0f,%d,%llu,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.0f,%.0f,%d,%d,%d,%d,%d\n",
                    methods::name(settings.method), kArenaNames[static_cast<int>(settings.rules.arena)],
                    round_trip_ms(options.conditions[player]),
                    round_trip_ms(options.conditions[1 - player]),
                    options.conditions[player].loss_percent,
                    static_cast<unsigned long long>(options.seed), player, m.shots, m.shots_hit,
                    m.shots_seen_hit, m.seen_refused, m.unseen_given, m.shots_unjudged,
                    m.hits_taken, m.hits_behind_cover, cover_median, cover_max, m.rounds[0],
                    m.rounds_won[0], m.rounds[1], m.rounds_won[1],
                    game.true_state().players[player].score);
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    bool grid = false;
    if (!arguments.empty() && std::string_view(arguments[0]) == "--grid") {
        grid = true;
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!options) {
        std::fprintf(stderr,
                     "usage: latency_hit_tool [--grid] [options]\n"
                     "  always with instant shots (--weapon is ignored)\n"
                     "  --grid  every method, the arenas peek, crossing and walls, five round\n"
                     "          trip pairs both ways round, losses of 0 and 5%%, seeds 1 to 8 (--method,\n"
                     "          --arena, --rtt, --loss and --seed are then ignored)\n%s",
                     cli::kUsage);
        return 2;
    }

    std::printf("method,arena,rtt_ms,opp_rtt_ms,loss_percent,seed,player,shots,shots_hit,"
                "shots_seen_hit,seen_refused,unseen_given,shots_unjudged,hits_taken,"
                "hits_behind_cover,cover_median_ms,cover_max_ms,rounds_moving,won_moving,"
                "rounds_holding,won_holding,score\n");
    if (!grid) {
        play(*options);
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
                        play(cell);
                    }
                }
            }
        }
    }
    return 0;
}
