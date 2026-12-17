// Plays a whole match between bots with the naive method and prints, as CSV,
// the delay between a key and the screen. With --sweep, plays one match per
// round trip from 0 to 300 ms, the other network options staying as given.
// The bots press the same keys at the same times in every match: only the
// network changes.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include "bots/random_inputs.hpp"
#include "cli/network_options.hpp"
#include "methods/naive.hpp"
#include "sim/sim.hpp"

namespace {

constexpr std::uint64_t kBotSeed = 2026;
// Enough for the last packets to arrive once the match is over.
constexpr int kDrainTicks = 120;

double milliseconds(double ticks) {
    return ticks * 1000.0 / sim::kTicksPerSecond;
}

// The delay with no jitter and no loss: each way, the packet waits for the
// first tick after it lands, so each one way trip is rounded up to whole ticks.
double expected_ms(const net::Conditions& conditions) {
    const long long one_way_ticks =
        (conditions.latency.count() * sim::kTicksPerSecond + 999'999) / 1'000'000;
    return milliseconds(static_cast<double>(2 * one_way_ticks));
}

void play(const cli::NetworkOptions& options) {
    methods::Naive game(options.conditions, options.seed);
    bots::RandomInputs bots(kBotSeed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.server_state())) {
        pressed = bots.next();
        game.tick(pressed);
    }
    for (int i = 0; i < kDrainTicks; ++i) {
        game.tick(pressed);
    }

    std::vector<int> delays;
    int repeated = 0;
    int skipped = 0;
    std::size_t unmeasured = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        delays.insert(delays.end(), metrics.delays.begin(), metrics.delays.end());
        repeated += metrics.repeated_inputs;
        skipped += metrics.skipped_inputs;
        unmeasured += game.unmeasured_changes(player);
    }
    std::ranges::sort(delays);
    const auto at = [&](double fraction) {
        return milliseconds(delays[static_cast<std::size_t>(fraction * (delays.size() - 1))]);
    };
    double total = 0.0;
    for (const int delay : delays) {
        total += milliseconds(delay);
    }
    const net::Conditions& c = options.conditions;
    std::printf("%.0f,%.0f,%d,%llu,%zu,%zu,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%d\n",
                static_cast<double>(c.latency.count()) * 2.0 / 1000.0,
                static_cast<double>(c.jitter.count()) / 1000.0, c.loss_percent,
                static_cast<unsigned long long>(options.seed), delays.size(), unmeasured,
                expected_ms(c), at(0.0), at(0.5), total / static_cast<double>(delays.size()),
                at(0.95), at(1.0), repeated, skipped);
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    const bool sweep = !arguments.empty() && std::string_view(arguments[0]) == "--sweep";
    if (sweep) {
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_network_options(arguments);
    if (!options) {
        std::fprintf(stderr, "usage: latency_delay_tool [--sweep] [network options]\n%s",
                     cli::kNetworkUsage);
        return 2;
    }

    std::printf("rtt_ms,jitter_ms,loss_percent,seed,changes,unmeasured,expected_ms,"
                "min_ms,median_ms,mean_ms,p95_ms,max_ms,repeated_inputs,skipped_inputs\n");
    if (!sweep) {
        play(*options);
        return 0;
    }
    for (int rtt = 0; rtt <= 300; rtt += 25) {
        cli::NetworkOptions swept = *options;
        swept.conditions.latency = std::chrono::microseconds(rtt * 500);
        play(swept);
    }
    return 0;
}
