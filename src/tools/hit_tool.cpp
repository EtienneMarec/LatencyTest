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
// With --trace <from>,<to>, plays one match as --hits does and prints what
// happened from tick `from` to tick `to`, one line each: every packet sent
// (kind i: keys to the server, s: a state to a client, p: a peer's keys;
// machines 0 and 1 the players, 2 the server; received empty if lost, two
// ticks if copied), what each screen showed at each tick (the rounds its score
// counts, whether it shows its player hidden from the other), and the shots
// and hits taken of --hits in those ticks. scripts/timeline.py draws it.
//
// With --peek, measures the peeker's advantage in `peek`: in each round, the
// tick the holder's screen first shows a clear line to the peeker, minus the
// tick the peeker's screen first shows one to the holder. Its two halves: how
// far the peeker's screen is ahead of the real game, and how far the holder's
// is behind it. One row per method, settings and pair of round trips (the
// peeker's first), pooling seeds 1 to 8 and both seat orders: naive,
// prediction and rollback at 0/0, 30/30, 30/200, 100/100, 150/150 and 200/200
// ms with 5% loss; prediction at 0/0, 30/30 and 150/150 with the buffer from 0
// to 2 and the interpolation from 0 to 3; rollback at 0/0, 30/30, 30/200 and
// 150/150 with the input delay from 0 to 3, and at 30/200 without time sync; and each
// method on a perfect network. Rounds where a screen never showed the other
// are counted, not measured. With rollback there is no server: the real game
// reaches tick T at the session's tick T, which a peer that waited for time
// sync shows later.
//
// With --spikes, plays naive, prediction under present and rewind 1,000 ms,
// and rollback, at 150/150 ms with the target conditions, in peek, crossing
// and walls, seeds 1 to 8, on seven networks: losses one by one; in bursts of
// 2, 4 and 8 packets (still 5%); and stalls of 100, 300 and 500 ms about
// every 5 s. Its rows add to those of --rules the network's bursts and stalls
// and the player's longest freeze: the most time their screen went without a
// newer key of the opponent.
//
// With --adaptive, plays prediction under present and rewind 1,000 ms,
// rollback with input delays 0 to 3, and adaptive with guess budgets 0 to 3
// and 6 and smoothing over 0, 3 and 6 ticks, at 30/30, 30/200, 200/30, 150/150 and
// 200/200 ms with 5% loss, in peek, crossing and walls, seeds 1 to 8. Its rows
// add to those of --rules the input delay (adaptive's first), the budget, the
// smoothing, the delay the player's peer ended with, the median delay of the
// player's own keys, the opponent jumps their screen showed, and how far
// glides showed the opponent from their place.
//
// The weapon is always the instant shot: slow bullets have no shot to judge.
// The bots draw their reaction times and aim errors from the match seed.

#include <algorithm>
#include <charconv>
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

// Median and maximum, in ms, of a list of ticks; 0 if empty.
std::array<double, 2> median_and_max_ms(std::vector<int> ticks) {
    if (ticks.empty()) {
        return {0.0, 0.0};
    }
    std::ranges::sort(ticks);
    return {tick_ms(ticks[(ticks.size() - 1) / 2]), tick_ms(ticks.back())};
}

// Which columns a row has: --grid's, --sweep's, or all.
// kSpikes: kAll, then the network's bursts and stalls and the screen's
// longest freeze.
// kAdaptive: kAll, then the input delay, smoothing and their effects.
enum class Columns { kGrid, kRule, kAll, kSpikes, kAdaptive };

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

void print_trace(const cli::Options& options, std::uint32_t from, std::uint32_t to) {
    methods::Session game(options.conditions, options.seed, duel_settings(options));
    game.trace(from, to);
    play_match(game, options.seed);
    const auto within = [&](std::uint32_t tick) { return tick >= from && tick <= to; };
    std::printf("event,player,from,to,kind,tick,received,first_tick,last_tick,rounds,hidden,"
                "pressed_tick,seen,hit,behind_cover\n");
    for (const methods::TracedPacket& packet : game.traced().packets) {
        std::string received;
        for (const std::uint32_t tick : packet.received_ticks) {
            received += (received.empty() ? "" : ";") + std::to_string(tick);
        }
        std::printf("packet,,%d,%d,%c,%u,%s,%u,%u,,,,,,\n", packet.from, packet.to, packet.kind,
                    packet.sent_tick, received.c_str(), packet.first_tick, packet.last_tick);
    }
    for (const methods::TracedScreen& screen : game.traced().screens) {
        std::printf("screen,%d,,,,%u,,,,%d,%d,,,,\n", screen.player, screen.tick, screen.rounds,
                    screen.hidden ? 1 : 0);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& m = game.metrics(player);
        for (const auto& shot : m.shot_events) {
            if (within(shot.pressed_tick) || within(shot.judged_tick)) {
                std::printf("shot,%d,,,,%u,,,,,,%u,%d,%d,\n", player, shot.judged_tick,
                            shot.pressed_tick, shot.seen ? 1 : 0, shot.hit ? 1 : 0);
            }
        }
        for (const auto& hit : m.hit_taken_events) {
            if (within(hit.tick)) {
                std::printf("taken,%d,,,,%u,,,,,,,,,%d\n", player, hit.tick,
                            hit.behind_cover ? 1 : 0);
            }
        }
    }
}

// "from,to": two ticks, from 1, the first no later than the second.
bool parse_range(std::string_view text, std::uint32_t& from, std::uint32_t& to) {
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos) {
        return false;
    }
    const auto read = [](std::string_view part, std::uint32_t& value) {
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
        return error == std::errc{} && end == part.data() + part.size();
    };
    return read(text.substr(0, comma), from) && read(text.substr(comma + 1), to) && from >= 1 &&
           from <= to;
}

// The value at a share q of a sorted list (q = 0.5: the lower middle).
int quantile(const std::vector<int>& sorted, double q) {
    return sorted[static_cast<std::size_t>(q * static_cast<double>(sorted.size() - 1))];
}

// One row of --peek: the rounds of `peek` where the peeker had round trip
// pair[0] and the holder pair[1], in matches with each seat order, seeds 1 to 8.
void peek_row(const cli::Options& base, std::array<int, 2> pair) {
    std::vector<int> advantages;
    std::vector<int> leads;
    std::vector<int> lags;
    int matches = 0;
    int rounds = 0;
    int holder_never_saw = 0;
    int peeker_never_saw = 0;
    int peeker_won = 0;
    const auto find = [](const std::vector<methods::PlayerMetrics::SightEvent>& events,
                         std::uint16_t round) -> const methods::PlayerMetrics::SightEvent* {
        const auto found = std::ranges::find(events, round, &methods::PlayerMetrics::SightEvent::round);
        return found == events.end() ? nullptr : &*found;
    };
    const int seat_orders = pair[0] == pair[1] ? 1 : 2;
    for (int order = 0; order < seat_orders; ++order) {
        // The seat of the player with the peeker's round trip.
        const int seat = order;
        for (std::uint64_t seed = 1; seed <= 8; ++seed) {
            cli::Options cell = base;
            cell.seed = seed;
            cell.conditions[seat].latency = std::chrono::microseconds(pair[0] * 500);
            cell.conditions[1 - seat].latency = std::chrono::microseconds(pair[1] * 500);
            methods::Session game(cell.conditions, seed, duel_settings(cell));
            play_match(game, seed);
            ++matches;
            const methods::PlayerMetrics& self = game.metrics(seat);
            peeker_won += self.rounds_won[0];
            for (std::uint16_t round = 0; round < game.true_state().round; ++round) {
                if (sim::mover(sim::Arena::kPeek, round) != seat) {
                    continue;
                }
                ++rounds;
                const auto* peeker = find(self.sight_events, round);
                const auto* holder = find(game.metrics(1 - seat).sight_events, round);
                const auto* truth = find(game.true_sights(), round);
                if (peeker == nullptr) {
                    ++peeker_never_saw;
                    continue;
                }
                if (holder == nullptr) {
                    ++holder_never_saw;
                    continue;
                }
                advantages.push_back(static_cast<int>(holder->tick) - static_cast<int>(peeker->tick));
                if (truth != nullptr) {
                    leads.push_back(static_cast<int>(truth->tick) - static_cast<int>(peeker->tick));
                    lags.push_back(static_cast<int>(holder->tick) - static_cast<int>(truth->tick));
                }
            }
        }
    }
    std::ranges::sort(advantages);
    std::ranges::sort(leads);
    std::ranges::sort(lags);
    const auto ms = [](const std::vector<int>& sorted, double q) {
        return sorted.empty() ? std::string() : std::to_string(static_cast<int>(tick_ms(quantile(sorted, q))));
    };
    const methods::Settings& settings = base.settings;
    const methods::Method method = settings.method;
    const net::Conditions& network = base.conditions[0];
    std::printf("%s,%d,%d,%d,%lld,%s,%s,%s,%s,%d,%d,%zu,%d,%d,%s,%s,%s,%s,%s,%s,%s,%d\n",
                methods::name(method), pair[0], pair[1], network.loss_percent,
                static_cast<long long>(network.jitter.count() / 1000),
                !methods::peer_to_peer(method) ? std::to_string(settings.buffer_ticks).c_str() : "",
                method == methods::Method::kPrediction
                    ? std::to_string(settings.interpolation_ticks).c_str()
                    : "",
                methods::peer_to_peer(method) ? std::to_string(settings.input_delay_ticks).c_str()
                                                     : "",
                methods::peer_to_peer(method) ? (settings.time_sync ? "on" : "off") : "",
                matches, rounds, advantages.size(), holder_never_saw, peeker_never_saw,
                ms(advantages, 0.1).c_str(), ms(advantages, 0.5).c_str(), ms(advantages, 0.9).c_str(),
                ms(leads, 0.5).c_str(), ms(leads, 0.9).c_str(), ms(lags, 0.5).c_str(),
                ms(lags, 0.9).c_str(), peeker_won);
}

void play_peek(const cli::Options& options) {
    std::printf("method,peeker_rtt_ms,holder_rtt_ms,loss_percent,jitter_ms,buffer,interp,delay,sync,"
                "matches,rounds,both_saw,holder_never_saw,peeker_never_saw,advantage_p10_ms,"
                "advantage_median_ms,advantage_p90_ms,lead_median_ms,lead_p90_ms,lag_median_ms,"
                "lag_p90_ms,peeker_won\n");
    using methods::Method;
    cli::Options base = options;
    base.settings.rules.arena = sim::Arena::kPeek;
    for (net::Conditions& conditions : base.conditions) {
        conditions.loss_percent = 5;
    }
    // Both pairs of an unequal pair: each player peeks in half the rounds.
    const auto rows = [](const cli::Options& cell, std::array<int, 2> pair) {
        peek_row(cell, pair);
        if (pair[0] != pair[1]) {
            peek_row(cell, {pair[1], pair[0]});
        }
    };
    constexpr std::array<int, 2> kPairs[] = {{0, 0},     {30, 30},   {30, 200},
                                             {100, 100}, {150, 150}, {200, 200}};
    for (const Method method : {Method::kNaive, Method::kPrediction, Method::kRollback}) {
        cli::Options cell = base;
        cell.settings.method = method;
        for (const auto& pair : kPairs) {
            rows(cell, pair);
        }
    }
    // What the server's buffer and the client's interpolation add (the
    // defaults, 2 and 3, are above).
    for (const auto& pair : {std::array{0, 0}, std::array{30, 30}, std::array{150, 150}}) {
        for (int buffer = 0; buffer <= 2; ++buffer) {
            for (int interpolation = 0; interpolation <= 3; ++interpolation) {
                if (buffer == options.settings.buffer_ticks &&
                    interpolation == options.settings.interpolation_ticks) {
                    continue;
                }
                cli::Options cell = base;
                cell.settings.method = Method::kPrediction;
                cell.settings.buffer_ticks = buffer;
                cell.settings.interpolation_ticks = interpolation;
                rows(cell, pair);
            }
        }
    }
    // What rollback's input delay changes (the default, 2, is above).
    for (const auto& pair :
         {std::array{0, 0}, std::array{30, 30}, std::array{30, 200}, std::array{150, 150}}) {
        for (int delay = 0; delay <= 3; ++delay) {
            if (delay == options.settings.input_delay_ticks) {
                continue;
            }
            cli::Options cell = base;
            cell.settings.method = Method::kRollback;
            cell.settings.input_delay_ticks = delay;
            rows(cell, pair);
        }
    }
    // Without time sync, neither peer waits for the other.
    {
        cli::Options cell = base;
        cell.settings.method = Method::kRollback;
        cell.settings.time_sync = false;
        rows(cell, {30, 200});
    }
    // Each method on a perfect network: no latency, jitter, loss, copies or
    // reordering.
    for (const Method method : {Method::kNaive, Method::kPrediction, Method::kRollback}) {
        cli::Options cell = base;
        cell.settings.method = method;
        for (net::Conditions& conditions : cell.conditions) {
            conditions = net::Conditions{};
        }
        rows(cell, {0, 0});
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
            std::printf(",%s,%s,%d,%.0f,%.0f,%d", methods::name(settings.hit_rule),
                        rewind ? std::to_string(static_cast<int>(
                                     tick_ms(settings.rewind_limit_ticks))).c_str()
                               : "",
                        m.shots_rewound, rewind_median, rewind_max,
                        game.server_metrics(player).dropped_shots);
        }
        if (columns == Columns::kAll || columns == Columns::kSpikes || columns == Columns::kAdaptive) {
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
        if (columns == Columns::kSpikes) {
            const net::Conditions& network = options.conditions[player];
            std::printf(",%d,%lld,%lld,%.0f", network.burst_packets,
                        static_cast<long long>(network.spike_every.count() / 1000),
                        static_cast<long long>(network.spike_length.count() / 1000),
                        tick_ms(m.longest_freeze));
        }
        if (columns == Columns::kAdaptive) {
            const bool peers = methods::peer_to_peer(settings.method);
            const bool adapts = settings.method == methods::Method::kAdaptive;
            std::vector<int> own = m.own_delays;
            const auto [own_median, own_max] = median_and_max_ms(own);
            std::vector<double> glides = game.client_metrics(player).glide_offsets;
            std::ranges::sort(glides);
            const auto text = [](bool shown, int value) { return shown ? std::to_string(value) : std::string(); };
            std::printf(",%s,%s,%s,%s,%.0f,%d,%s,%s",
                        text(peers, settings.input_delay_ticks).c_str(),
                        text(adapts, settings.guess_budget_ticks).c_str(),
                        text(adapts, settings.smooth_ticks).c_str(),
                        text(peers, peers ? game.peer(player).input_delay() : 0).c_str(), own_median,
                        m.opponent_jumps,
                        text(adapts, glides.empty() ? 0 : static_cast<int>(glides[(glides.size() - 1) / 2] + 0.5)).c_str(),
                        text(adapts, glides.empty() ? 0 : static_cast<int>(glides.back() + 0.5)).c_str());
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
    const bool peek = mode == "--peek";
    const bool spikes = mode == "--spikes";
    const bool adaptive = mode == "--adaptive";
    const bool trace = mode == "--trace";
    std::uint32_t trace_from = 0;
    std::uint32_t trace_to = 0;
    bool range_ok = true;
    if (trace) {
        range_ok = arguments.size() >= 2 && parse_range(arguments[1], trace_from, trace_to);
        arguments = arguments.subspan(std::min<std::size_t>(arguments.size(), 2));
    }
    if (grid || sweep || rules || trades || hits || peek || spikes || adaptive) {
        arguments = arguments.subspan(1);
    }
    const auto options = cli::parse_options(arguments);
    if (!options || !range_ok) {
        std::fprintf(stderr,
                     "usage: latency_hit_tool [--grid | --sweep | --rules | --trades | --hits | --peek |\n"
                     "                         --spikes | --adaptive | --trace <from>,<to>]\n"
                     "                        [options]\n"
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
                     "  --hits  one match: its shots and hits taken, one line each\n"
                     "  --trace one match, from tick <from> to tick <to>: every packet sent and\n"
                     "          when it arrived, what each screen showed, the shots and hits taken\n"
                     "  --peek  the peeker's advantage in peek: every method, round trips from\n"
                     "          0/0 to 200/200, prediction's buffer and interpolation, rollback's\n"
                     "          input delay, 5%% loss, seeds 1 to 8, one row per setting\n"
                     "  --spikes naive, prediction (present, rewind) and rollback at 150/150, with\n"
                     "          losses in bursts and stalls, peek, crossing and walls, seeds 1 to 8\n"
                     "  --adaptive prediction (present, rewind), rollback with delays 0 to 3 and\n"
                     "          adaptive with guess budgets 0 to 3 and 6 and smoothing 0, 3 and 6, at\n"
                     "          30/30, 30/200, 200/30, 150/150 and 200/200, peek, crossing and\n"
                     "          walls, 5%% loss, seeds 1 to 8\n%s",
                     cli::kUsage);
        return 2;
    }
    if (hits) {
        print_events(*options);
        return 0;
    }
    if (trace) {
        print_trace(*options, trace_from, trace_to);
        return 0;
    }
    if (peek) {
        play_peek(*options);
        return 0;
    }

    std::printf("method,arena,rtt_ms,opp_rtt_ms,loss_percent,seed,player,shots,shots_hit,"
                "shots_seen_hit,seen_refused,unseen_given,shots_unjudged,hits_taken,"
                "hits_behind_cover,cover_median_ms,cover_max_ms,rounds_moving,won_moving,"
                "rounds_holding,won_holding,score%s%s%s\n",
                grid ? ""
                     : ",hit_rule,rewind_limit_ms,shots_rewound,rewind_median_ms,rewind_max_ms,"
                       "shots_dropped",
                grid || sweep ? ""
                              : ",rtt_measured_ms,threshold_ms,shots_cover_refused,claims_too_old,"
                                "claims_too_far,claims_blocked,trades,claim_gap_median_px,"
                                "claim_gap_max_px,trade_window_ms",
                spikes     ? ",burst_packets,spike_every_ms,spike_length_ms,freeze_max_ms"
                : adaptive ? ",delay_ticks,guess_budget_ticks,smooth_ticks,delay_end_ticks,"
                             "own_delay_median_ms,opp_jumps,glide_median_px,glide_max_px"
                           : "");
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
    if (spikes) {
        struct Rule {
            methods::Method method;
            methods::HitRule rule;
        };
        constexpr Rule kRules[] = {
            {methods::Method::kNaive, methods::HitRule::kPresent},
            {methods::Method::kPrediction, methods::HitRule::kPresent},
            {methods::Method::kPrediction, methods::HitRule::kRewind},
            {methods::Method::kRollback, methods::HitRule::kPresent},
        };
        // Burst length, and stall length about every 5 s (0: none).
        constexpr std::array<int, 2> kNetworks[] = {{1, 0}, {2, 0},   {4, 0},  {8, 0},
                                                    {1, 100}, {1, 300}, {1, 500}};
        for (const sim::Arena arena : kDuelArenas) {
            for (const auto& [burst, stall] : kNetworks) {
                for (const Rule& rule : kRules) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = cell_of(rule.method, arena, {150, 150}, seed);
                        cell.settings.hit_rule = rule.rule;
                        cell.settings.rewind_limit_ticks = 1'000 * sim::kTicksPerSecond / 1000;
                        for (net::Conditions& conditions : cell.conditions) {
                            conditions.burst_packets = burst;
                            if (stall > 0) {
                                conditions.spike_every = std::chrono::milliseconds(5000);
                                conditions.spike_length = std::chrono::milliseconds(stall);
                            }
                        }
                        play(cell, Columns::kSpikes);
                    }
                }
            }
        }
        return 0;
    }
    if (adaptive) {
        struct Setting {
            methods::Method method;
            methods::HitRule rule;
            int delay;
            int budget;
            int smooth;
        };
        std::vector<Setting> settings{
            {methods::Method::kPrediction, methods::HitRule::kPresent, 2, 2, 0},
            {methods::Method::kPrediction, methods::HitRule::kRewind, 2, 2, 0}};
        for (int delay = 0; delay <= 3; ++delay) {
            settings.push_back({methods::Method::kRollback, methods::HitRule::kPresent, delay, 2, 0});
        }
        // 6: delay 0 at every round trip here.
        for (const int budget : {0, 1, 2, 3, 6}) {
            for (const int smooth : {0, 3, 6}) {
                settings.push_back({methods::Method::kAdaptive, methods::HitRule::kPresent, 2, budget, smooth});
            }
        }
        constexpr std::array<int, 2> kRoundTrips[] = {
            {30, 30}, {30, 200}, {200, 30}, {150, 150}, {200, 200}};
        for (const sim::Arena arena : kDuelArenas) {
            for (const auto& pair : kRoundTrips) {
                for (const Setting& setting : settings) {
                    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                        cli::Options cell = cell_of(setting.method, arena, pair, seed);
                        cell.settings.hit_rule = setting.rule;
                        cell.settings.rewind_limit_ticks = 1'000 * sim::kTicksPerSecond / 1000;
                        cell.settings.input_delay_ticks = setting.delay;
                        cell.settings.guess_budget_ticks = setting.budget;
                        cell.settings.smooth_ticks = setting.smooth;
                        play(cell, Columns::kAdaptive);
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
