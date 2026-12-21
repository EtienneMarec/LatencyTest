// Measures what a rollback costs: the time to go back N ticks and play them
// again, for N from 1 to the largest limit allowed, against the time of a
// normal tick. Prints CSV.
//
// Two rollback peers play a whole match of random bots on a perfect network,
// in this process. At every tick, each depth is replayed many times in a row,
// so that the clock's resolution (100 ns on Windows) does not matter, and the
// cost is averaged over every situation of the match.
//
// --crowd measures the same for a heavier game (bench::World, step 19): the
// game plus N bodies that bump into each other, for N from 0 to 4,096, with
// bench::Rollback, which keeps and restores worlds as RollbackPeer keeps
// states. One row per crowd and depth; depth 0 is a normal tick (play and
// save). The times change at every run.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <vector>

#include "bench/crowd.hpp"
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


// The crowds measured: a tick costs about 0.2 µs with none and 16 ms with the
// largest, more than a whole frame.
constexpr int kCrowds[] = {0, 64, 128, 256, 384, 512, 768, 1024, 1280, 1536, 1792, 2048, 2560, 3072, 4096};
constexpr std::uint64_t kCrowdSeed = 19;
// Every depth is measured once every kRollbackEvery ticks: at the largest
// crowds, measuring them all at every tick would take minutes per crowd.
constexpr std::uint32_t kRollbackEvery = 30;

int bench_crowd() {
    constexpr double kFrameUs = 1'000'000.0 / sim::kTicksPerSecond;
    std::printf("crowd,replayed_ticks,samples,mean_us,us_per_tick_replayed,share_of_frame\n");
    for (const int crowd : kCrowds) {
        bench::Rollback rollback(bench::initial_world(crowd, kCrowdSeed));
        bench::World straight = rollback.world();
        bots::RandomInputs bots(kBotSeed);
        // Fewer ticks for the largest crowds, and the cheap ones repeated so
        // that the clock's resolution does not matter.
        const std::uint32_t ticks = crowd <= 1024 ? 600 : 240;
        const int repeats = crowd <= 256 ? kRepeats : 1;

        Clock::duration normal{};
        std::vector<Clock::duration> replays(kDeepest + 1);
        std::vector<long long> counts(kDeepest + 1);
        for (std::uint32_t tick = 1; tick <= ticks; ++tick) {
            const sim::Inputs inputs = bots.next();
            const Clock::time_point started = Clock::now();
            rollback.play(inputs);
            normal += Clock::now() - started;
            bench::step(straight, inputs);
            if (tick % kRollbackEvery != 0) {
                continue;
            }
            for (int depth = 1; depth <= kDeepest; ++depth) {
                const Clock::time_point replaying = Clock::now();
                for (int i = 0; i < repeats; ++i) {
                    rollback.play_again(depth);
                }
                replays[depth] += Clock::now() - replaying;
                counts[depth] += repeats;
            }
        }
        // Going back and playing again must give back the world played
        // straight, or the times measured something else.
        if (!(rollback.world() == straight)) {
            std::fprintf(stderr, "the replays changed the world with %d bodies\n", crowd);
            return 1;
        }
        const double normal_us = nanoseconds(normal) / 1000.0 / ticks;
        std::printf("%d,0,%u,%.2f,,%.5f\n", crowd, ticks, normal_us, normal_us / kFrameUs);
        for (int depth = 1; depth <= kDeepest; ++depth) {
            const double mean = nanoseconds(replays[depth]) / 1000.0 / static_cast<double>(counts[depth]);
            std::printf("%d,%d,%lld,%.2f,%.2f,%.5f\n", crowd, depth, counts[depth], mean, mean / depth,
                        mean / kFrameUs);
        }
        std::fflush(stdout);
    }
    return 0;
}

int bench_peers() {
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

}  // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        return bench_peers();
    }
    if (argc == 2 && std::strcmp(argv[1], "--crowd") == 0) {
        return bench_crowd();
    }
    std::fprintf(stderr,
                 "usage: latency_bench [--crowd]\n"
                 "  without option: the cost of a rollback of each depth in this game\n"
                 "  --crowd: the same with 0 to 4,096 bodies beside the game (step 19)\n");
    return 2;
}
