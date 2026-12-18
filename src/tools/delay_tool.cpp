// Plays a whole match between bots and prints, as CSV, what each player sees:
// the delay between a key and their own screen and the opponent's, and how
// much the screen jumps or is corrected. With --sweep, plays one match per
// round trip from 0 to 300 ms, the other options staying as given. The bots
// press the same keys at the same times in every match: only the network and
// the method change.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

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

void play(const cli::Options& options) {
    methods::Session game(options.conditions, options.seed, options.settings);
    bots::RandomInputs bots(kBotSeed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.server_state())) {
        pressed = bots.next();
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
    std::size_t unmeasured = 0;
    int missing = 0;
    int own_jumps = 0;
    int opponent_jumps = 0;
    int holds = 0;
    int interpolated = 0;
    int without_bullet = 0;
    int undone = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        const methods::ClientMetrics& client = game.client_metrics(player);
        append(own_delays, metrics.own_delays);
        append(opponent_delays, metrics.opponent_delays);
        append(corrections, client.corrections);
        append(hit_gaps, metrics.hit_gaps);
        append(spawn_gaps, metrics.spawn_gaps);
        unmeasured += game.unmeasured_own(player) + game.unmeasured_opponent(player);
        missing += game.server_metrics(player).missing_inputs;
        own_jumps += metrics.own_jumps;
        opponent_jumps += metrics.opponent_jumps;
        holds += client.opponent_holds;
        interpolated += client.opponent_interpolated;
        without_bullet += metrics.hits_without_bullet;
        undone += metrics.undone_hits;
    }
    const double tick_ms = milliseconds(1.0);
    const Summary own = summarize(own_delays, tick_ms);
    const Summary opponent = summarize(opponent_delays, tick_ms);
    const Summary correction = summarize(corrections, 1.0);
    const Summary hit = summarize(hit_gaps, 1.0);
    const Summary spawn = summarize(spawn_gaps, 1.0);
    const Expected wanted = expected(options);
    const net::Conditions& c = options.conditions;
    const methods::Settings& settings = options.settings;
    std::printf("%.0f,%.0f,%d,%llu,%s,%d,%d,%s,%zu,%zu,"
                "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,"
                "%zu,%.1f,%.1f,%d,%d,%d,%d,%zu,%.1f,%.1f,%d,%d,%.1f,%.1f\n",
                static_cast<double>(c.latency.count()) * 2.0 / 1000.0,
                static_cast<double>(c.jitter.count()) / 1000.0, c.loss_percent,
                static_cast<unsigned long long>(options.seed),
                settings.method == methods::Method::kNaive ? "naive" : "prediction",
                settings.buffer_ticks, settings.interpolation_ticks,
                settings.bullets == methods::BulletView::kAllPredicted ? "all" : "own",
                own_delays.size(), unmeasured,
                wanted.own_ms, own.median, own.mean, own.p95, own.max,
                wanted.opponent_ms, opponent.median, opponent.mean, opponent.p95, opponent.max,
                missing, corrections.size(), correction.mean, correction.max, own_jumps,
                opponent_jumps, holds, interpolated, hit_gaps.size() + static_cast<std::size_t>(without_bullet),
                hit.median, hit.max, without_bullet, undone, spawn.median, spawn.max);
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    const bool sweep = !arguments.empty() && std::string_view(arguments[0]) == "--sweep";
    if (sweep) {
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!options) {
        std::fprintf(stderr, "usage: latency_delay_tool [--sweep] [options]\n%s",
                     cli::kUsage);
        return 2;
    }

    std::printf("rtt_ms,jitter_ms,loss_percent,seed,method,buffer_ticks,interp_ticks,bullets,"
                "changes,unmeasured,"
                "own_expected_ms,own_median_ms,own_mean_ms,own_p95_ms,own_max_ms,"
                "opp_expected_ms,opp_median_ms,opp_mean_ms,opp_p95_ms,opp_max_ms,missing_inputs,"
                "corrections,correction_mean_px,correction_max_px,own_jumps,opp_jumps,"
                "opp_holds,opp_interpolated,hits,hit_gap_median_px,hit_gap_max_px,"
                "hits_without_bullet,undone_hits,spawn_gap_median_px,spawn_gap_max_px\n");
    if (!sweep) {
        play(*options);
        return 0;
    }
    for (int rtt = 0; rtt <= 300; rtt += 25) {
        cli::Options swept = *options;
        swept.conditions.latency = std::chrono::microseconds(rtt * 500);
        play(swept);
    }
    return 0;
}
