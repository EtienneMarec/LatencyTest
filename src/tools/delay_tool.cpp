// Plays a whole match between bots and prints, as CSV, what each player sees:
// the delay between a key and their own screen and the opponent's, and how
// much the screen jumps or is corrected. With --sweep, plays one match per
// round trip from 0 to 300 ms, the other options staying as given.
//
// By default the bots press random keys, the same at the same times in every
// match: only the network and the method change. With --aim, they walk
// towards the opponent they see on their screen and fire, so that they hit
// each other; their keys then depend on what they see.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include "bots/aimer.hpp"
#include "bots/random_inputs.hpp"
#include "cli/options.hpp"
#include "methods/session.hpp"
#include "sim/sim.hpp"

namespace {

constexpr std::uint64_t kBotSeed = 2026;
// Enough for the last packets to arrive once the match is over.
constexpr int kDrainTicks = 120;

double milliseconds(double ticks) {
    return ticks * 1000.0 / sim::kTicksPerSecond;
}

// The delays with no jitter and no loss. Each way, the packet waits for the
// first tick after it lands, so each one way trip is rounded up to whole
// ticks; then the server keeps the input for its buffer. Prediction shows the
// player's own keys at once, and the opponent a few ticks later still.
// Rollback shows own keys after the input delay, and the opponent's after one
// trip, or the input delay if it is longer.
struct Expected {
    double own_ms;
    double opponent_ms;
};

Expected expected(const cli::Options& options) {
    const methods::Settings& settings = options.settings;
    const long long one_way_ticks =
        (options.conditions.latency.count() * sim::kTicksPerSecond + 999'999) / 1'000'000;
    const double naive = milliseconds(static_cast<double>(2 * one_way_ticks + settings.buffer_ticks));
    if (settings.method == methods::Method::kNaive) {
        return {naive, naive};
    }
    if (settings.method == methods::Method::kRollback) {
        const long long delay = settings.input_delay_ticks;
        return {milliseconds(static_cast<double>(delay)),
                milliseconds(static_cast<double>(std::max(one_way_ticks, delay)))};
    }
    return {0.0, naive + milliseconds(settings.interpolation_ticks)};
}

// Median, mean, 95th percentile and maximum of a list, sorted in place.
struct Summary {
    double median = 0.0;
    double mean = 0.0;
    double p95 = 0.0;
    double max = 0.0;
};

template <typename T>
Summary summarize(std::vector<T>& values, double scale) {
    if (values.empty()) {
        return {};
    }
    std::ranges::sort(values);
    const auto at = [&](double fraction) {
        return scale * static_cast<double>(
                           values[static_cast<std::size_t>(fraction * static_cast<double>(values.size() - 1))]);
    };
    double total = 0.0;
    for (const T value : values) {
        total += static_cast<double>(value);
    }
    return {at(0.5), scale * total / static_cast<double>(values.size()), at(0.95), at(1.0)};
}

template <typename T>
void append(std::vector<T>& to, const std::vector<T>& from) {
    to.insert(to.end(), from.begin(), from.end());
}

void play(const cli::Options& options, bool aim) {
    methods::Session game(options.conditions, options.seed, options.settings);
    bots::RandomInputs random_bots(kBotSeed);
    bots::Aimer aimers(kBotSeed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.true_state())) {
        pressed = aim ? aimers.next({&game.screen(0), &game.screen(1)}) : random_bots.next();
        game.tick(pressed);
    }
    for (int i = 0; i < kDrainTicks; ++i) {
        game.tick(pressed);
    }

    // Both players together.
    std::vector<int> own_delays;
    std::vector<int> opponent_delays;
    std::vector<double> corrections;
    std::vector<double> hit_gaps;
    std::vector<double> spawn_gaps;
    std::vector<double> jump_sizes;
    std::size_t unmeasured = 0;
    int missing = 0;
    int own_jumps = 0;
    int opponent_jumps = 0;
    int holds = 0;
    int interpolated = 0;
    int without_bullet = 0;
    int undone = 0;
    std::vector<int> rollbacks;
    int limit_waits = 0;
    int sync_waits = 0;
    std::uint32_t desync = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        const methods::ClientMetrics& client = game.client_metrics(player);
        append(own_delays, metrics.own_delays);
        append(opponent_delays, metrics.opponent_delays);
        append(corrections, client.corrections);
        append(hit_gaps, metrics.hit_gaps);
        append(spawn_gaps, metrics.spawn_gaps);
        append(jump_sizes, metrics.opponent_jump_sizes);
        unmeasured += game.unmeasured_own(player) + game.unmeasured_opponent(player);
        missing += game.server_metrics(player).missing_inputs;
        own_jumps += metrics.own_jumps;
        opponent_jumps += metrics.opponent_jumps;
        holds += client.opponent_holds;
        interpolated += client.opponent_interpolated;
        without_bullet += metrics.hits_without_bullet;
        undone += metrics.undone_hits;
        append(rollbacks, client.rollbacks);
        limit_waits += client.limit_waits;
        sync_waits += client.sync_waits;
        if (options.settings.method == methods::Method::kRollback) {
            desync = std::max(desync, game.peer(player).desync_tick().value_or(0));
        }
    }
    long long replayed = 0;
    for (const int depth : rollbacks) {
        replayed += depth;
    }
    const double tick_ms = milliseconds(1.0);
    const Summary own = summarize(own_delays, tick_ms);
    const Summary opponent = summarize(opponent_delays, tick_ms);
    const Summary correction = summarize(corrections, 1.0);
    const Summary hit = summarize(hit_gaps, 1.0);
    const Summary spawn = summarize(spawn_gaps, 1.0);
    const Summary depth = summarize(rollbacks, 1.0);
    const Summary jump = summarize(jump_sizes, 1.0);
    const Expected wanted = expected(options);
    const net::Conditions& c = options.conditions;
    const methods::Settings& settings = options.settings;
    int server_hits = 0;
    for (const sim::Player& player : game.true_state().players) {
        server_hits += player.score;
    }
    std::printf("%.0f,%.0f,%d,%llu,%s,%s,%d,%d,%s,%zu,%zu,"
                "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,"
                "%zu,%.1f,%.1f,%d,%d,%d,%d,%d,%zu,%.1f,%.1f,%d,%d,%.1f,%.1f,"
                "%d,%d,%zu,%lld,%.2f,%.0f,%d,%d,%u,%.1f,%.1f,%.1f\n",
                static_cast<double>(c.latency.count()) * 2.0 / 1000.0,
                static_cast<double>(c.jitter.count()) / 1000.0, c.loss_percent,
                static_cast<unsigned long long>(options.seed), aim ? "aim" : "random",
                methods::name(settings.method),
                settings.buffer_ticks, settings.interpolation_ticks,
                settings.bullets == methods::BulletView::kAllPredicted ? "all" : "own",
                own_delays.size(), unmeasured,
                wanted.own_ms, own.median, own.mean, own.p95, own.max,
                wanted.opponent_ms, opponent.median, opponent.mean, opponent.p95, opponent.max,
                missing, corrections.size(), correction.mean, correction.max, own_jumps,
                opponent_jumps, holds, interpolated, server_hits, hit_gaps.size() + static_cast<std::size_t>(without_bullet),
                hit.median, hit.max, without_bullet, undone, spawn.median, spawn.max,
                settings.input_delay_ticks, settings.rollback_limit, rollbacks.size(), replayed,
                depth.mean, depth.max, limit_waits, sync_waits, desync, jump.median, jump.mean,
                jump.max);
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    bool sweep = false;
    bool aim = false;
    while (!arguments.empty()) {
        const std::string_view flag = arguments[0];
        if (flag == "--sweep") {
            sweep = true;
        } else if (flag == "--aim") {
            aim = true;
        } else {
            break;
        }
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!options) {
        std::fprintf(stderr, "usage: latency_delay_tool [--sweep] [--aim] [options]\n%s",
                     cli::kUsage);
        return 2;
    }

    std::printf("rtt_ms,jitter_ms,loss_percent,seed,bots,method,buffer_ticks,interp_ticks,bullets,"
                "changes,unmeasured,"
                "own_expected_ms,own_median_ms,own_mean_ms,own_p95_ms,own_max_ms,"
                "opp_expected_ms,opp_median_ms,opp_mean_ms,opp_p95_ms,opp_max_ms,missing_inputs,"
                "corrections,correction_mean_px,correction_max_px,own_jumps,opp_jumps,"
                "opp_holds,opp_interpolated,server_hits,hits_seen,hit_gap_median_px,hit_gap_max_px,"
                "hits_without_bullet,undone_hits,spawn_gap_median_px,spawn_gap_max_px,"
                "delay_ticks,rollback_limit,rollbacks,replayed_ticks,rollback_mean_ticks,"
                "rollback_max_ticks,limit_waits,sync_waits,desync_tick,opp_jump_median_px,"
                "opp_jump_mean_px,opp_jump_max_px\n");
    if (!sweep) {
        play(*options, aim);
        return 0;
    }
    for (int rtt = 0; rtt <= 300; rtt += 25) {
        cli::Options swept = *options;
        swept.conditions.latency = std::chrono::microseconds(rtt * 500);
        play(swept, aim);
    }
    return 0;
}
