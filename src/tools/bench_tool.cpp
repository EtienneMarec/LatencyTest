// Measures what a rollback costs: the time to go back N ticks and play them
// again, for N from 1 to the largest limit allowed, against the time of a
// normal tick. Prints CSV.
//
// Two rollback peers play a whole match of random bots on a perfect network,
// in this process. At every tick, each depth is replayed many times in a row,
// so that the clock's resolution (100 ns on Windows) does not matter, and the
// cost is averaged over every situation of the match.

#include <chrono>
#include <cstdio>
#include <optional>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/rollback.hpp"
#include "sim/sim.hpp"

namespace {

constexpr std::uint64_t kBotSeed = 2026;
constexpr int kRepeats = 20;
constexpr int kDeepest = 16;

using Clock = std::chrono::steady_clock;

double nanoseconds(Clock::duration duration) {
    return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
}

}  // namespace

int main() {
    methods::Settings settings{.method = methods::Method::kRollback,
                               .input_delay_ticks = 0,
                               .rollback_limit = kDeepest};
    methods::RollbackPeer blue(0, settings);
    methods::RollbackPeer red(1, settings);
    bots::RandomInputs bots(kBotSeed);

    Clock::duration normal{};
    long long normal_ticks = 0;
    std::vector<Clock::duration> replays(kDeepest + 1);
    std::vector<long long> replay_counts(kDeepest + 1);
    while (blue.state().tick < sim::kMatchTicks) {
        const sim::Inputs pressed = bots.next();
        // A normal tick of Blue's machine: take the keys, send, receive, play.
        const Clock::time_point started = Clock::now();
        const std::optional<protocol::PeerMessage> from_blue = blue.begin_tick(pressed[0]);
        normal += Clock::now() - started;
        const std::optional<protocol::PeerMessage> from_red = red.begin_tick(pressed[1]);
        std::vector<protocol::PeerMessage> to_blue;
        std::vector<protocol::PeerMessage> to_red;
        if (from_red) {
            to_blue.push_back(*from_red);
        }
        if (from_blue) {
            to_red.push_back(*from_blue);
        }
        const Clock::time_point ending = Clock::now();
        blue.end_tick(to_blue);
        normal += Clock::now() - ending;
        ++normal_ticks;
        red.end_tick(to_red);

        for (int depth = 1; depth <= kDeepest; ++depth) {
            if (static_cast<std::uint32_t>(depth) > blue.state().tick) {
                break;
            }
            const Clock::time_point replaying = Clock::now();
            for (int i = 0; i < kRepeats; ++i) {
                blue.replay_for_benchmark(depth);
            }
            replays[depth] += Clock::now() - replaying;
            replay_counts[depth] += kRepeats;
        }
    }
    if (blue.confirmed_hashes() != red.confirmed_hashes()) {
        std::fprintf(stderr, "the replays changed the game\n");
        return 1;
    }

    std::printf("replayed_ticks,rollbacks,mean_ns,ns_per_tick_replayed,share_of_16ms_tick\n");
    const double normal_ns = nanoseconds(normal) / static_cast<double>(normal_ticks);
    std::printf("0,%lld,%.1f,,%.6f\n", normal_ticks, normal_ns, normal_ns / 16'666'667.0);
    for (int depth = 1; depth <= kDeepest; ++depth) {
        const double mean = nanoseconds(replays[depth]) / static_cast<double>(replay_counts[depth]);
        std::printf("%d,%lld,%.1f,%.1f,%.6f\n", depth, replay_counts[depth], mean, mean / depth,
                    mean / 16'666'667.0);
    }
    return 0;
}
