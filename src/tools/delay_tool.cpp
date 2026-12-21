// Plays a whole match between bots and prints, as CSV, what each player sees:
// the delay between a key and their own screen and the opponent's, and how
// much the screen jumps or is corrected. With --sweep, plays one match per
// round trip from 0 to 300 ms, the other options staying as given. With
// --grid, plays every method at round trips of 0, 50, 100, 150 and 250 ms and
// losses of 0, 1, 5 and 10%, with seeds 1 to 8 and both kinds of bots.
//
// With --spikes, plays every method at the target conditions on seven
// networks: losses one by one, losses in bursts of 2, 4 and 8 packets (still
// 5%), and stalls of 100, 300 and 500 ms about every 5 s, seeds 1 to 8, both
// kinds of bots. Its rows add the network's burst and stalls, and the longest
// time a screen went without a newer key of the opponent.
//
// With --adaptive, plays prediction, rollback with input delays 0 to 3 and
// adaptive with guess budgets 0 to 3 and 6 and smoothing over 0, 3 and 6 ticks, at
// round trips of 30, 100, 150 and 200 ms (5% loss, the target jitter), seeds 1
// to 8, both kinds of bots. Its rows add the budget, the smoothing, the delay
// each peer ended with, the round trip it measured and how far glides showed
// the opponent from their place.
//
// With --bandwidth, plays naive, prediction, rollback and adaptive (default
// settings) at round trips of 30, 100, 150 and 200 ms and losses of 0, 5 and
// 10% (the target jitter, copies and reordering), seeds 1 to 8, both kinds of
// bots, and prints other rows: one per player, what they sent (up) and were
// sent (down) until the match ended, in packets and bytes as the protocol
// encodes them, and per second with and without the IPv4 and UDP headers.
//
// With --histories, plays the four methods with key histories of 1, 2, 4 and
// 8 ticks, at the target conditions with losses of 0, 5 and 10% one by one,
// then 5% in bursts of 2, 4 and 8 packets, seeds 1 to 8, both kinds of bots.
// Its rows are --spikes' rows plus the history and the bytes a second each
// player sent and was sent on the wire until the match ended (mean of the two).
//
// With --routes, plays prediction, rollback (delay 2) and adaptive (once and
// follow) through two route changes at 20 s, 50 to 200 ms and 200 to 50 ms
// round trip (5% loss, the target jitter), seeds 1 to 8, both kinds of bots,
// and prints other rows: one per match and 5 s of the match, with what was
// measured in it. --route-trace plays the same with seed 1 and random bots
// only, by second.
//
// With --budget, plays rollback at round trips of 100, 150 and 250 ms (5%
// loss, the grid's network), seeds 1 to 8, both kinds of bots, with the input
// delay and rollback limit of the grid (2 and 8), lower limits (6 to 2) or
// more delay (3 to 6). Its rows add the frames the peers played (both
// together) and how many of them went back 1 to 8 ticks: with a heavier game,
// what each frame costs (step 19).
//
// --timing <file> also writes how long each machine worked per tick, as CSV.
// Those times change from one run to the next; the main CSV does not.
//
// By default the bots press random keys, the same at the same times in every
// match: only the network and the method change. With --aim, they walk
// towards the opponent they see on their screen and fire, so that they hit
// each other; their keys then depend on what they see.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bots/aimer.hpp"
#include "bots/random_inputs.hpp"
#include "cli/options.hpp"
#include "methods/session.hpp"
#include "sim/sim.hpp"

namespace {

constexpr std::uint64_t kBotSeed = 2026;

// The networks of --spikes, from the target conditions.
struct SpikeNetwork {
    int burst_packets;
    int spike_length_ms;  // About every 5 s; 0: none.

    [[nodiscard]] net::Conditions apply(net::Conditions conditions) const {
        conditions.burst_packets = burst_packets;
        if (spike_length_ms > 0) {
            conditions.spike_every = std::chrono::milliseconds(5000);
            conditions.spike_length = std::chrono::milliseconds(spike_length_ms);
        }
        return conditions;
    }
};
constexpr SpikeNetwork kSpikeNetworks[] = {{1, 0}, {2, 0}, {4, 0}, {8, 0},
                                           {1, 100}, {1, 300}, {1, 500}};
// The settings of --adaptive.
struct AdaptiveCell {
    methods::Method method;
    int delay_ticks;   // Rollback: the delay; adaptive: the first one.
    int budget_ticks;  // Adaptive only.
    int smooth_ticks;  // Adaptive only.
};
std::vector<AdaptiveCell> adaptive_cells() {
    std::vector<AdaptiveCell> cells{{methods::Method::kPrediction, 2, 2, 0}};
    for (int delay = 0; delay <= 3; ++delay) {
        cells.push_back({methods::Method::kRollback, delay, 2, 0});
    }
    // 6: delay 0 at every round trip measured here.
    for (const int budget : {0, 1, 2, 3, 6}) {
        for (const int smooth : {0, 3, 6}) {
            cells.push_back({methods::Method::kAdaptive, 2, budget, smooth});
        }
    }
    return cells;
}
constexpr int kAdaptiveRoundTrips[] = {30, 100, 150, 200};
// The networks of --bandwidth: the round trips of --adaptive, by loss.
constexpr int kBandwidthLosses[] = {0, 5, 10};
// The networks of --histories: losses one by one, then in bursts.
constexpr net::Conditions history_network(int loss_percent, int burst_packets) {
    net::Conditions conditions = net::kTargetConditions;
    conditions.loss_percent = loss_percent;
    conditions.burst_packets = burst_packets;
    return conditions;
}
constexpr net::Conditions kHistoryNetworks[] = {history_network(0, 1), history_network(5, 1),
                                                history_network(10, 1), history_network(5, 2),
                                                history_network(5, 4), history_network(5, 8)};
constexpr int kHistories[] = {1, 2, 4, 8};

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
        (options.conditions[0].latency.count() * sim::kTicksPerSecond + 999'999) / 1'000'000;
    const double naive = milliseconds(static_cast<double>(2 * one_way_ticks + settings.buffer_ticks));
    if (settings.method == methods::Method::kNaive) {
        return {naive, naive};
    }
    if (methods::peer_to_peer(settings.method)) {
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

std::int64_t steady_nanoseconds() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

constexpr const char* kTimingHeader =
    "rtt_ms,loss_percent,seed,bots,method,machine,replayed_ticks,ticks,mean_us,median_us,"
    "p99_us,max_us\n";

// One line per machine for all its ticks ("all"), then for a rollback peer, one
// per number of ticks played again within a tick.
void write_timing(std::ostream& out, const cli::Options& options, bool aim,
                  const methods::Session& game) {
    constexpr const char* kMachines[] = {"blue", "red", "server"};
    for (int machine = 0; machine <= methods::Session::kServerMachine; ++machine) {
        const std::vector<methods::WorkSample>& samples = game.work(machine);
        if (samples.empty()) {
            continue;
        }
        std::map<int, std::vector<std::int64_t>> by_replayed;
        std::vector<std::int64_t> all;
        for (const methods::WorkSample& sample : samples) {
            all.push_back(sample.nanoseconds);
            if (methods::peer_to_peer(options.settings.method)) {
                by_replayed[sample.replayed_ticks].push_back(sample.nanoseconds);
            }
        }
        const auto line = [&](const std::string& replayed, std::vector<std::int64_t>& times) {
            const std::size_t count = times.size();
            const Summary summary = summarize(times, 1e-3);
            std::ranges::sort(times);
            const double p99 =
                1e-3 * static_cast<double>(times[static_cast<std::size_t>(0.99 * static_cast<double>(count - 1))]);
            char text[160];
            std::snprintf(text, sizeof(text), "%.0f,%d,%llu,%s,%s,%s,%s,%zu,%.3f,%.3f,%.3f,%.3f\n",
                         static_cast<double>(options.conditions[0].latency.count()) * 2.0 / 1000.0,
                         options.conditions[0].loss_percent,
                         static_cast<unsigned long long>(options.seed), aim ? "aim" : "random",
                         methods::name(options.settings.method), kMachines[machine],
                         replayed.c_str(), count, summary.mean, summary.median, p99, summary.max);
            out << text;
        };
        line("all", all);
        for (auto& [replayed, times] : by_replayed) {
            line(std::to_string(replayed), times);
        }
    }
}

// A clock that never moves: the session then records, for each frame of a
// peer, how many ticks it played again, and no time at all.
std::int64_t no_nanoseconds() { return 0; }

// --budget: the deepest rollback counted, the grid's limit.
constexpr int kBudgetDepths = 8;

void play(const cli::Options& options, bool aim, std::ostream* timing = nullptr,
          bool network_columns = false, bool adaptive_columns = false,
          bool history_columns = false, bool budget_columns = false) {
    methods::Session game(options.conditions[0], options.seed, options.settings);
    if (timing != nullptr) {
        game.time_work(steady_nanoseconds);
    } else if (budget_columns) {
        game.time_work(no_nanoseconds);
    }
    bots::RandomInputs random_bots(kBotSeed);
    bots::Aimer aimers(kBotSeed);
    sim::Inputs pressed{};
    long long match_ticks = 0;
    while (!sim::match_over(game.true_state())) {
        pressed = aim ? aimers.next({&game.screen(0), &game.screen(1)}) : random_bots.next();
        game.tick(pressed);
        ++match_ticks;
    }
    // On the wire until the match ends, both players: what they sent, and
    // what they were sent.
    std::int64_t up_wire = 0;
    std::int64_t down_wire = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const int other = methods::peer_to_peer(options.settings.method)
                              ? 1 - player
                              : methods::Session::kServerMachine;
        up_wire += game.traffic(player, other).wire_bytes();
        down_wire += game.traffic(other, player).wire_bytes();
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
        if (methods::peer_to_peer(options.settings.method)) {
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
    const net::Conditions& c = options.conditions[0];
    const methods::Settings& settings = options.settings;
    int server_hits = 0;
    for (const sim::Player& player : game.true_state().players) {
        server_hits += player.score;
    }
    std::printf("%.0f,%.0f,%d,%llu,%s,%s,%d,%d,%s,%zu,%zu,"
                "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,"
                "%zu,%.1f,%.1f,%d,%d,%d,%d,%d,%zu,%.1f,%.1f,%d,%d,%.1f,%.1f,"
                "%d,%d,%zu,%lld,%.2f,%.0f,%d,%d,%u,%.1f,%.1f,%.1f",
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
    if (network_columns) {
        int freeze = 0;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            freeze = std::max(freeze, game.metrics(player).longest_freeze);
        }
        std::printf(",%d,%lld,%lld,%.0f", c.burst_packets,
                    static_cast<long long>(c.spike_every.count() / 1000),
                    static_cast<long long>(c.spike_length.count() / 1000), milliseconds(freeze));
    }
    if (adaptive_columns) {
        // Empty where the method has no such thing.
        const bool peers = methods::peer_to_peer(settings.method);
        const bool adapts = settings.method == methods::Method::kAdaptive;
        std::vector<int> trips;
        std::vector<double> glides;
        std::size_t changes = 0;
        std::string delays;
        for (int player = 0; player < sim::kPlayerCount && peers; ++player) {
            const methods::ClientMetrics& client = game.client_metrics(player);
            append(trips, client.round_trips);
            append(glides, client.glide_offsets);
            changes += client.delay_changes.size();
            delays += (player == 0 ? "" : " ") + std::to_string(game.peer(player).input_delay());
        }
        const Summary trip = summarize(trips, 1.0);
        const Summary glide = summarize(glides, 1.0);
        const auto number = [](bool shown, double value, const char* format) {
            char text[32] = "";
            if (shown) {
                std::snprintf(text, sizeof text, format, value);
            }
            return std::string(text);
        };
        std::printf(",%s,%s,%s,%s,%s,%s,%s,%s",
                    number(adapts, settings.guess_budget_ticks, "%.0f").c_str(),
                    number(adapts, settings.smooth_ticks, "%.0f").c_str(), delays.c_str(),
                    number(adapts, static_cast<double>(changes), "%.0f").c_str(),
                    number(adapts, trip.median, "%.0f").c_str(),
                    number(adapts, static_cast<double>(glides.size()), "%.0f").c_str(),
                    number(adapts, glide.median, "%.1f").c_str(),
                    number(adapts, glide.max, "%.1f").c_str());
    }
    if (history_columns) {
        const double seconds =
            static_cast<double>(match_ticks) / sim::kTicksPerSecond * sim::kPlayerCount;
        std::printf(",%d,%.1f,%.1f", settings.input_history_ticks,
                    static_cast<double>(up_wire) / seconds, static_cast<double>(down_wire) / seconds);
    }
    if (budget_columns) {
        // Both peers. The limit of every --budget setting is at most
        // kBudgetDepths, so no frame goes back further.
        std::array<long long, kBudgetDepths + 1> back{};
        long long frames = 0;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            for (const methods::WorkSample& sample : game.work(player)) {
                ++frames;
                ++back[static_cast<std::size_t>(std::min(sample.replayed_ticks, kBudgetDepths))];
            }
        }
        std::printf(",%lld", frames);
        for (int back_ticks = 1; back_ticks <= kBudgetDepths; ++back_ticks) {
            std::printf(",%lld", back[static_cast<std::size_t>(back_ticks)]);
        }
    }
    std::printf("\n");
    if (timing != nullptr) {
        write_timing(*timing, options, aim, game);
    }
}

// Step 18: the round trip of the first 20 s, then of the rest.
struct Route {
    int from_ms;
    int to_ms;
};
constexpr Route kRoutes[] = {{50, 200}, {200, 50}};
constexpr int kRouteChangeSeconds = 20;

struct RouteMethod {
    methods::Method method;
    methods::Adapt adapt;
};
constexpr RouteMethod kRouteMethods[] = {{methods::Method::kPrediction, methods::Adapt::kOnce},
                                         {methods::Method::kRollback, methods::Adapt::kOnce},
                                         {methods::Method::kAdaptive, methods::Adapt::kOnce},
                                         {methods::Method::kAdaptive, methods::Adapt::kFollow}};

constexpr const char* kRouteHeader =
    "rtt_from_ms,rtt_to_ms,change_s,loss_percent,seed,bots,method,adapt,window_start_s,"
    "window_s,own_changes,own_mean_ms,own_p95_ms,opp_changes,opp_mean_ms,opp_p95_ms,own_jumps,"
    "opp_jumps,missing_inputs,limit_waits,rollbacks,delay_blue,delay_red,round_trip_median_ms\n";

// Step 20: the methods with a server, with step 18's columns that mean
// something for them, plus the frames without the opponent's state and what
// Pace::kFollow did: keys waited for and skipped by the server, ticks the
// opponent was held back and stepped forward on the clients' screens.
// change_s is empty when the round trip does not change.
constexpr const char* kPaceHeader =
    "rtt_from_ms,rtt_to_ms,change_s,loss_percent,seed,bots,method,pace,window_start_s,"
    "window_s,own_changes,own_mean_ms,own_p95_ms,opp_changes,opp_mean_ms,opp_p95_ms,own_jumps,"
    "opp_jumps,missing_inputs,opp_holds,server_waits,server_skips,opp_waits,opp_steps,"
    "round_trip_median_ms\n";

constexpr Route kPaceRoutes[] = {{50, 200}, {200, 50}, {50, 50}, {150, 150}, {200, 200}};

// One match, cut in windows of window_ticks of the network's clock; one row
// per window, with what was measured in it: a key's delays count in the
// window where the screen showed it. The last window ends with the match,
// and also holds what was measured while the network drained.
// With `paces`, the columns of kPaceHeader instead of kRouteHeader.
void play_route(const cli::Options& options, bool aim, const Route& route, int window_ticks,
                bool paces = false) {
    methods::Session game(options.conditions[0], options.seed, options.settings);
    bots::RandomInputs random_bots(kBotSeed);
    bots::Aimer aimers(kBotSeed);
    const methods::Settings& settings = options.settings;
    const bool peers = methods::peer_to_peer(settings.method);

    // Where each list and count stood at the start of the window.
    struct Mark {
        std::array<std::size_t, sim::kPlayerCount> own{};
        std::array<std::size_t, sim::kPlayerCount> opponent{};
        std::array<std::size_t, sim::kPlayerCount> trips{};
        std::array<std::size_t, sim::kPlayerCount> rollbacks{};
        int own_jumps = 0;
        int opponent_jumps = 0;
        int missing = 0;
        int limit_waits = 0;
        int opponent_holds = 0;
        int server_waits = 0;
        int server_skips = 0;
        int opponent_waits = 0;
        int opponent_steps = 0;
    };
    const auto mark = [&] {
        Mark now;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const methods::PlayerMetrics& metrics = game.metrics(player);
            const methods::ClientMetrics& client = game.client_metrics(player);
            now.own[player] = metrics.own_delays.size();
            now.opponent[player] = metrics.opponent_delays.size();
            now.trips[player] = peers ? client.round_trips.size()
                                      : game.server_metrics(player).round_trips.size();
            now.rollbacks[player] = client.rollbacks.size();
            now.own_jumps += metrics.own_jumps;
            now.opponent_jumps += metrics.opponent_jumps;
            now.missing += game.server_metrics(player).missing_inputs;
            now.limit_waits += client.limit_waits;
            now.opponent_holds += client.opponent_holds;
            now.server_waits += game.server_metrics(player).pace_holds;
            now.server_skips += game.server_metrics(player).pace_skips;
            now.opponent_waits += client.pace_holds;
            now.opponent_steps += client.pace_steps;
        }
        return now;
    };
    const auto slice = [](const auto& values, std::size_t from, auto& to) {
        to.insert(to.end(), values.begin() + static_cast<std::ptrdiff_t>(from), values.end());
    };
    const net::Conditions& c = options.conditions[0];
    Mark start;
    long long window_start = 0;
    const auto write = [&](long long end) {
        const Mark now = mark();
        std::vector<int> own;
        std::vector<int> opponent;
        std::vector<int> trips;
        std::size_t rollbacks = now.rollbacks[0] + now.rollbacks[1] - start.rollbacks[0] -
                                start.rollbacks[1];
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const methods::PlayerMetrics& metrics = game.metrics(player);
            slice(metrics.own_delays, start.own[player], own);
            slice(metrics.opponent_delays, start.opponent[player], opponent);
            slice(peers ? game.client_metrics(player).round_trips
                        : game.server_metrics(player).round_trips,
                  start.trips[player], trips);
        }
        const double tick_ms = milliseconds(1.0);
        const std::size_t own_count = own.size();
        const std::size_t opponent_count = opponent.size();
        const Summary own_delay = summarize(own, tick_ms);
        const Summary opponent_delay = summarize(opponent, tick_ms);
        const Summary trip = summarize(trips, tick_ms);
        if (paces) {
            const std::string change =
                route.from_ms != route.to_ms ? std::to_string(kRouteChangeSeconds) : "";
            std::printf("%d,%d,%s,%d,%llu,%s,%s,%s,%g,%g,%zu,%.1f,%.1f,%zu,%.1f,%.1f,%d,%d,%d,%d,"
                        "%d,%d,%d,%d,%.1f\n",
                        route.from_ms, route.to_ms, change.c_str(), c.loss_percent,
                        static_cast<unsigned long long>(options.seed), aim ? "aim" : "random",
                        methods::name(settings.method), methods::name(settings.pace),
                        static_cast<double>(window_start) / sim::kTicksPerSecond,
                        static_cast<double>(end - window_start) / sim::kTicksPerSecond, own_count,
                        own_delay.mean, own_delay.p95, opponent_count, opponent_delay.mean,
                        opponent_delay.p95, now.own_jumps - start.own_jumps,
                        now.opponent_jumps - start.opponent_jumps, now.missing - start.missing,
                        now.opponent_holds - start.opponent_holds,
                        now.server_waits - start.server_waits,
                        now.server_skips - start.server_skips,
                        now.opponent_waits - start.opponent_waits,
                        now.opponent_steps - start.opponent_steps, trip.median);
            start = now;
            window_start = end;
            return;
        }
        std::string delays = ",";
        if (peers) {
            delays = std::to_string(game.peer(0).input_delay()) + "," +
                     std::to_string(game.peer(1).input_delay());
        }
        std::printf("%d,%d,%d,%d,%llu,%s,%s,%s,%g,%g,%zu,%.1f,%.1f,%zu,%.1f,%.1f,%d,%d,%d,%d,%zu,%s,"
                    "%.1f\n",
                    route.from_ms, route.to_ms, kRouteChangeSeconds, c.loss_percent,
                    static_cast<unsigned long long>(options.seed), aim ? "aim" : "random",
                    methods::name(settings.method),
                    settings.method == methods::Method::kAdaptive ? methods::name(settings.adapt)
                                                                  : "",
                    static_cast<double>(window_start) / sim::kTicksPerSecond,
                    static_cast<double>(end - window_start) / sim::kTicksPerSecond, own_count,
                    own_delay.mean, own_delay.p95, opponent_count, opponent_delay.mean,
                    opponent_delay.p95, now.own_jumps - start.own_jumps,
                    now.opponent_jumps - start.opponent_jumps, now.missing - start.missing,
                    now.limit_waits - start.limit_waits, rollbacks, delays.c_str(), trip.median);
        start = now;
        window_start = end;
    };

    sim::Inputs pressed{};
    long long ticks = 0;
    while (!sim::match_over(game.true_state())) {
        pressed = aim ? aimers.next({&game.screen(0), &game.screen(1)}) : random_bots.next();
        game.tick(pressed);
        ++ticks;
        if (ticks % window_ticks == 0 && !sim::match_over(game.true_state())) {
            write(ticks);
        }
    }
    for (int i = 0; i < kDrainTicks; ++i) {
        game.tick(pressed);
    }
    write(ticks);
}

void play_routes(const cli::Options& options, bool trace) {
    std::printf("%s", kRouteHeader);
    for (const Route& route : kRoutes) {
        for (const RouteMethod& method : kRouteMethods) {
            for (const bool aiming : {false, true}) {
                for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                    if (trace && (aiming || seed > 1)) {
                        continue;
                    }
                    cli::Options cell = options;
                    cell.settings.method = method.method;
                    cell.settings.adapt = method.adapt;
                    for (net::Conditions& c : cell.conditions) {
                        c = net::kTargetConditions;
                        c.latency = std::chrono::microseconds(route.from_ms * 500);
                        c.change_at = std::chrono::seconds(kRouteChangeSeconds);
                        c.changed_latency = std::chrono::microseconds(route.to_ms * 500);
                    }
                    cell.seed = seed;
                    play_route(cell, aiming, route,
                               (trace ? 1 : 5) * static_cast<int>(sim::kTicksPerSecond));
                }
            }
        }
    }
}

// With `trace`, prediction through the two route changes only, seed 1 and
// random bots, by second.
void play_paces(const cli::Options& options, bool trace) {
    std::printf("%s", kPaceHeader);
    for (const Route& route : kPaceRoutes) {
        const bool changes = route.from_ms != route.to_ms;
        for (const methods::Method method : {methods::Method::kNaive, methods::Method::kPrediction}) {
            if (trace && (!changes || method != methods::Method::kPrediction)) {
                continue;
            }
            for (const methods::Pace pace : {methods::Pace::kOnce, methods::Pace::kFollow}) {
                for (const bool aiming : {false, true}) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        if (trace && (aiming || seed > 1)) {
                            continue;
                        }
                        cli::Options cell = options;
                        cell.settings.method = method;
                        cell.settings.pace = pace;
                        for (net::Conditions& c : cell.conditions) {
                            c = net::kTargetConditions;
                            c.latency = std::chrono::microseconds(route.from_ms * 500);
                            if (changes) {
                                c.change_at = std::chrono::seconds(kRouteChangeSeconds);
                                c.changed_latency = std::chrono::microseconds(route.to_ms * 500);
                            }
                        }
                        cell.seed = seed;
                        play_route(cell, aiming, route,
                                   (trace ? 1 : 5) * static_cast<int>(sim::kTicksPerSecond), true);
                    }
                }
            }
        }
    }
}

constexpr const char* kBandwidthHeader =
    "rtt_ms,jitter_ms,loss_percent,seed,bots,method,delay_ticks,player,match_ticks,"
    "up_packets,up_bytes,up_largest_bytes,up_packets_per_s,up_bytes_per_s,up_wire_bytes_per_s,"
    "down_packets,down_bytes,down_largest_bytes,down_packets_per_s,down_bytes_per_s,"
    "down_wire_bytes_per_s\n";

// One match; two rows, one per player. Counts stop when the match ends: the
// ticks played after it, to drain the network, would only add what is sent
// while nobody plays.
void play_bandwidth(const cli::Options& options, bool aim) {
    methods::Session game(options.conditions[0], options.seed, options.settings);
    bots::RandomInputs random_bots(kBotSeed);
    bots::Aimer aimers(kBotSeed);
    long long ticks = 0;
    while (!sim::match_over(game.true_state())) {
        game.tick(aim ? aimers.next({&game.screen(0), &game.screen(1)}) : random_bots.next());
        ++ticks;
    }
    const methods::Settings& settings = options.settings;
    const bool peers = methods::peer_to_peer(settings.method);
    const double seconds = static_cast<double>(ticks) / sim::kTicksPerSecond;
    const net::Conditions& c = options.conditions[0];
    constexpr const char* kPlayers[] = {"blue", "red"};
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        // With rollback, a peer sends to the other; otherwise to the server.
        const int other = peers ? 1 - player : methods::Session::kServerMachine;
        const methods::Traffic& up = game.traffic(player, other);
        const methods::Traffic& down = game.traffic(other, player);
        const std::string delay = peers ? std::to_string(settings.input_delay_ticks) : "";
        std::printf("%.0f,%.0f,%d,%llu,%s,%s,%s,%s,%lld,"
                    "%lld,%lld,%lld,%.1f,%.1f,%.1f,%lld,%lld,%lld,%.1f,%.1f,%.1f\n",
                    static_cast<double>(c.latency.count()) * 2.0 / 1000.0,
                    static_cast<double>(c.jitter.count()) / 1000.0, c.loss_percent,
                    static_cast<unsigned long long>(options.seed), aim ? "aim" : "random",
                    methods::name(settings.method), delay.c_str(), kPlayers[player], ticks,
                    static_cast<long long>(up.packets), static_cast<long long>(up.bytes),
                    static_cast<long long>(up.largest), static_cast<double>(up.packets) / seconds,
                    static_cast<double>(up.bytes) / seconds,
                    static_cast<double>(up.wire_bytes()) / seconds,
                    static_cast<long long>(down.packets), static_cast<long long>(down.bytes),
                    static_cast<long long>(down.largest),
                    static_cast<double>(down.packets) / seconds,
                    static_cast<double>(down.bytes) / seconds,
                    static_cast<double>(down.wire_bytes()) / seconds);
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
    arguments = arguments.subspan(1);
    bool sweep = false;
    bool grid = false;
    bool spikes = false;
    bool adaptive = false;
    bool bandwidth = false;
    bool histories = false;
    bool routes = false;
    bool route_trace = false;
    bool paces = false;
    bool pace_trace = false;
    bool budget = false;
    bool aim = false;
    const char* timing_path = nullptr;
    bool ok = true;
    while (!arguments.empty()) {
        const std::string_view flag = arguments[0];
        if (flag == "--sweep") {
            sweep = true;
        } else if (flag == "--grid") {
            grid = true;
        } else if (flag == "--spikes") {
            spikes = true;
        } else if (flag == "--adaptive") {
            adaptive = true;
        } else if (flag == "--bandwidth") {
            bandwidth = true;
        } else if (flag == "--histories") {
            histories = true;
        } else if (flag == "--routes") {
            routes = true;
        } else if (flag == "--route-trace") {
            route_trace = true;
        } else if (flag == "--paces") {
            paces = true;
        } else if (flag == "--pace-trace") {
            pace_trace = true;
        } else if (flag == "--budget") {
            budget = true;
        } else if (flag == "--aim") {
            aim = true;
        } else if (flag == "--timing") {
            if (arguments.size() < 2) {
                ok = false;
                break;
            }
            timing_path = arguments[1];
            arguments = arguments.subspan(1);
        } else {
            break;
        }
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!ok || !options || (sweep ? 1 : 0) + (grid ? 1 : 0) + (spikes ? 1 : 0) + (adaptive ? 1 : 0) +
                (bandwidth ? 1 : 0) + (histories ? 1 : 0) + (routes ? 1 : 0) +
                (route_trace ? 1 : 0) + (paces ? 1 : 0) + (pace_trace ? 1 : 0) +
                (budget ? 1 : 0) > 1 ||
        ((bandwidth || routes || route_trace || paces || pace_trace) && timing_path != nullptr) ||
        !cli::same_network(*options)) {
        std::fprintf(stderr,
                     "usage: latency_delay_tool [--sweep | --grid | --spikes | --adaptive | --bandwidth |\n"
                     "       --histories | --routes | --route-trace | --paces | --pace-trace |\n"
                     "       --budget] [--aim]\n"
                     "       [--timing <file>]\n"
                     "       [options]\n"
                     "  (one network for both players: the network options take one value)\n"
                     "  --grid    every method, round trip and loss of the measures, seeds 1 to 8,\n"
                     "            random and aiming bots (--aim and --seed are then ignored)\n"
                     "  --spikes  every method at the target conditions, with losses in bursts\n"
                     "            and stalls, seeds 1 to 8, both kinds of bots\n"
                     "  --adaptive  prediction, rollback with delays 0 to 3, adaptive with guess\n"
                     "            budgets 0 to 3 and 6 and smoothing 0, 3 and 6, at 30, 100, 150 and\n"
                     "            200 ms round trip, seeds 1 to 8, both kinds of bots\n"
                     "  --bandwidth  naive, prediction, rollback and adaptive at 30, 100, 150 and\n"
                     "            200 ms round trip, 0, 5 and 10%% loss, seeds 1 to 8, both kinds of\n"
                     "            bots: what each player sent and received (not with --timing)\n"
                     "  --histories  the four methods with key histories of 1, 2, 4 and 8 ticks,\n"
                     "            150 ms, 0, 5 and 10%% loss, then 5%% in bursts of 2, 4 and 8\n"
                     "  --routes  prediction, rollback and adaptive once and follow, the round\n"
                     "            trip going from 50 to 200 ms at 20 s and back, seeds 1 to 8,\n"
                     "            both kinds of bots, by 5 s of match (not with --timing)\n"
                     "  --route-trace  the same, seed 1 and random bots, by second\n"
                     "  --paces  naive and prediction with --pace once and follow, through the\n"
                     "            same two changes and at a fixed 50, 150 and 200 ms, seeds 1 to\n"
                     "            8, both kinds of bots, by 5 s (not with --timing)\n"
                     "  --pace-trace  prediction through the two changes, seed 1 and random\n"
                     "            bots, by second\n"
                     "  --budget  rollback at 100, 150 and 250 ms, 5%% loss, with lower limits or\n"
                     "            more input delay, seeds 1 to 8, both kinds of bots, and the\n"
                     "            frames that went back 1 to 8 ticks\n"
                     "  --timing  also writes each machine's work time per tick to this file\n%s",
                     cli::kUsage);
        return 2;
    }
    std::ofstream timing_file;
    std::ostream* timing = nullptr;
    if (timing_path != nullptr) {
        timing_file.open(timing_path);
        timing = &timing_file;
        timing_file << kTimingHeader;
    }

    if (routes || route_trace) {
        play_routes(*options, route_trace);
        return 0;
    }
    if (paces || pace_trace) {
        play_paces(*options, pace_trace);
        return 0;
    }
    if (bandwidth) {
        std::printf("%s", kBandwidthHeader);
        constexpr methods::Method kMethods[] = {methods::Method::kNaive,
                                                methods::Method::kPrediction,
                                                methods::Method::kRollback,
                                                methods::Method::kAdaptive};
        for (const methods::Method method : kMethods) {
            for (const int loss : kBandwidthLosses) {
                for (const int rtt : kAdaptiveRoundTrips) {
                    for (const bool aiming : {false, true}) {
                        for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                            cli::Options cell = *options;
                            cell.settings.method = method;
                            for (net::Conditions& c : cell.conditions) {
                                c = net::kTargetConditions;
                                c.loss_percent = loss;
                                c.latency = std::chrono::microseconds(rtt * 500);
                            }
                            cell.seed = seed;
                            play_bandwidth(cell, aiming);
                        }
                    }
                }
            }
        }
        return 0;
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
                "opp_jump_mean_px,opp_jump_max_px%s\n",
                histories  ? ",burst_packets,spike_every_ms,spike_length_ms,freeze_max_ms,"
                             "history_ticks,up_wire_bytes_per_s,down_wire_bytes_per_s"
                : spikes   ? ",burst_packets,spike_every_ms,spike_length_ms,freeze_max_ms"
                : adaptive ? ",guess_budget_ticks,smooth_ticks,delay_end_ticks,delay_changes,"
                             "round_trip_median_ticks,glided_ticks,glide_median_px,glide_max_px"
                : budget   ? ",frames,frames_back_1,frames_back_2,frames_back_3,frames_back_4,"
                             "frames_back_5,frames_back_6,frames_back_7,frames_back_8"
                           : "");
    if (grid) {
        constexpr methods::Method kMethods[] = {methods::Method::kNaive,
                                                methods::Method::kPrediction,
                                                methods::Method::kRollback};
        constexpr int kRoundTrips[] = {0, 50, 100, 150, 250};
        constexpr int kLosses[] = {0, 1, 5, 10};
        for (const methods::Method method : kMethods) {
            for (const int loss : kLosses) {
                for (const int rtt : kRoundTrips) {
                    for (const bool aiming : {false, true}) {
                        for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                            cli::Options cell = *options;
                            cell.settings.method = method;
                            for (net::Conditions& c : cell.conditions) {
                                c.loss_percent = loss;
                                c.latency = std::chrono::microseconds(rtt * 500);
                            }
                            cell.seed = seed;
                            play(cell, aiming, timing);
                        }
                    }
                }
            }
        }
    } else if (histories) {
        constexpr methods::Method kMethods[] = {methods::Method::kNaive,
                                                methods::Method::kPrediction,
                                                methods::Method::kRollback,
                                                methods::Method::kAdaptive};
        for (const methods::Method method : kMethods) {
            for (const net::Conditions& network : kHistoryNetworks) {
                for (const int history : kHistories) {
                    for (const bool aiming : {false, true}) {
                        for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                            cli::Options cell = *options;
                            cell.settings.method = method;
                            cell.settings.input_history_ticks = history;
                            for (net::Conditions& c : cell.conditions) {
                                c = network;
                            }
                            cell.seed = seed;
                            play(cell, aiming, timing, true, false, true);
                        }
                    }
                }
            }
        }
    } else if (spikes) {
        constexpr methods::Method kMethods[] = {methods::Method::kNaive,
                                                methods::Method::kPrediction,
                                                methods::Method::kRollback};
        for (const methods::Method method : kMethods) {
            for (const SpikeNetwork& network : kSpikeNetworks) {
                for (const bool aiming : {false, true}) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = *options;
                        cell.settings.method = method;
                        for (net::Conditions& c : cell.conditions) {
                            c = network.apply(net::kTargetConditions);
                        }
                        cell.seed = seed;
                        play(cell, aiming, timing, true);
                    }
                }
            }
        }
    } else if (adaptive) {
        for (const AdaptiveCell& setting : adaptive_cells()) {
            for (const int rtt : kAdaptiveRoundTrips) {
                for (const bool aiming : {false, true}) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = *options;
                        cell.settings.method = setting.method;
                        cell.settings.input_delay_ticks = setting.delay_ticks;
                        cell.settings.guess_budget_ticks = setting.budget_ticks;
                        cell.settings.smooth_ticks = setting.smooth_ticks;
                        for (net::Conditions& c : cell.conditions) {
                            c = net::kTargetConditions;
                            c.latency = std::chrono::microseconds(rtt * 500);
                        }
                        cell.seed = seed;
                        play(cell, aiming, timing, false, true);
                    }
                }
            }
        }
    } else if (budget) {
        // (input delay, rollback limit): the grid's, lower limits, more delay.
        constexpr std::pair<int, int> kBudgetSettings[] = {
            {2, 8}, {2, 6}, {2, 5}, {2, 4}, {2, 3}, {2, 2}, {3, 8}, {4, 8}, {5, 8}, {6, 8}};
        constexpr int kBudgetRoundTrips[] = {100, 150, 250};
        for (const auto& [delay, limit] : kBudgetSettings) {
            for (const int rtt : kBudgetRoundTrips) {
                for (const bool aiming : {false, true}) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = *options;
                        cell.settings.method = methods::Method::kRollback;
                        cell.settings.input_delay_ticks = delay;
                        cell.settings.rollback_limit = limit;
                        for (net::Conditions& c : cell.conditions) {
                            c.loss_percent = 5;
                            c.latency = std::chrono::microseconds(rtt * 500);
                        }
                        cell.seed = seed;
                        play(cell, aiming, timing, false, false, false, true);
                    }
                }
            }
        }
    } else if (sweep) {
        for (int rtt = 0; rtt <= 300; rtt += 25) {
            cli::Options swept = *options;
            for (net::Conditions& c : swept.conditions) {
                c.latency = std::chrono::microseconds(rtt * 500);
            }
            play(swept, aim, timing);
        }
    } else {
        play(*options, aim, timing);
    }
    if (timing != nullptr && !timing_file.flush()) {
        std::fprintf(stderr, "cannot write %s\n", timing_path);
        return 1;
    }
    return 0;
}
