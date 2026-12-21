// One player of a rollback match over real UDP, played by a bot, without a
// window; adaptive with --method adaptive. Start one per player, on one machine or two:
//
//   latency_peer --player 0 --hashes a.csv
//   latency_peer --player 1 --hashes b.csv
//   latency_peer --compare a.csv b.csv
//
// Each writes the hash of every confirmed tick, and prints what it measured as
// one CSV line. --compare gives the first tick where two hash files differ.
//
// The network conditions given (by default the target ones) are added on top
// of the real network. --clock-rate makes this player's clock run faster or
// slower, as two real machines' clocks do.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "app/tick_clock.hpp"
#include "bots/random_inputs.hpp"
#include "cli/options.hpp"
#include "online/peer_link.hpp"

namespace {

constexpr std::uint64_t kBotSeed = 2026;
// After the last tick is confirmed, keep sending this long, so that the other
// player gets the last keys and hashes too.
constexpr auto kLinger = std::chrono::seconds(1);
constexpr auto kConnectTimeout = std::chrono::seconds(30);
constexpr auto kSilenceTimeout = std::chrono::seconds(5);

constexpr const char* kUsage =
    "usage: latency_peer --player <0|1> [--local a.b.c.d:port] [--remote a.b.c.d:port]\n"
    "                    [--clock-rate 1.0] [--hashes <file>] [options]\n"
    "       latency_peer --compare <file> <file>\n"
    "  --player      which player this is; on one machine, player N listens on\n"
    "                127.0.0.1:700N and sends to the other port\n"
    "  --clock-rate  this player's clock speed, from 0.5 to 2\n"
    "  --hashes      file for the hash of every confirmed tick\n"
    "network conditions are added on top of the real network; ";

bool write_hashes(const char* path, const std::vector<std::uint64_t>& hashes) {
    std::ofstream out(path);
    out << "tick,hash\n";
    for (std::size_t i = 0; i < hashes.size(); ++i) {
        char line[40];
        std::snprintf(line, sizeof(line), "%zu,%016llx\n", i + 1,
                      static_cast<unsigned long long>(hashes[i]));
        out << line;
    }
    return static_cast<bool>(out);
}

std::vector<std::string> read_lines(const char* path) {
    std::ifstream in(path);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    return lines;
}

// The first tick where the two files differ: the first wrong state.
int compare(const char* a_path, const char* b_path) {
    const std::vector<std::string> a = read_lines(a_path);
    const std::vector<std::string> b = read_lines(b_path);
    if (a.empty() || b.empty()) {
        std::fprintf(stderr, "cannot read %s\n", a.empty() ? a_path : b_path);
        return 2;
    }
    const std::size_t common = std::min(a.size(), b.size());
    for (std::size_t i = 1; i < common; ++i) {
        if (a[i] != b[i]) {
            std::printf("first difference at tick %zu\n", i);
            return 1;
        }
    }
    std::printf("same %zu ticks%s\n", common - 1, a.size() == b.size() ? "" : ", one file is longer");
    return a.size() == b.size() ? 0 : 1;
}

double median(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::ranges::sort(values);
    return values[values.size() / 2];
}

struct Arguments {
    int player = -1;
    double clock_rate = 1.0;
    const char* hashes = nullptr;
    std::optional<net::Address> local;
    std::optional<net::Address> remote;
    cli::Options options;
};

std::optional<Arguments> parse_arguments(std::span<const char* const> arguments) {
    Arguments result;
    while (arguments.size() >= 2) {
        const std::string_view name = arguments[0];
        const std::string_view text = arguments[1];
        if (name == "--player") {
            if (text != "0" && text != "1") {
                return std::nullopt;
            }
            result.player = text == "0" ? 0 : 1;
        } else if (name == "--clock-rate") {
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(),
                                                      result.clock_rate);
            if (error != std::errc{} || end != text.data() + text.size() ||
                result.clock_rate < 0.5 || result.clock_rate > 2.0) {
                return std::nullopt;
            }
        } else if (name == "--hashes") {
            result.hashes = arguments[1];
        } else if (name == "--local" || name == "--remote") {
            const auto address = net::parse_address(text);
            if (!address) {
                return std::nullopt;
            }
            (name == "--local" ? result.local : result.remote) = address;
        } else {
            break;
        }
        arguments = arguments.subspan(2);
    }
    const auto options = cli::parse_options(arguments);
    if (!options || result.player < 0) {
        return std::nullopt;
    }
    result.options = *options;
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<const char* const> all(argv, static_cast<std::size_t>(argc));
    if (all.size() == 4 && std::string_view(all[1]) == "--compare") {
        return compare(all[2], all[3]);
    }
    const auto arguments = parse_arguments(all.subspan(1));
    if (!arguments) {
        std::fprintf(stderr, "%s%s", kUsage, cli::kUsage);
        return 2;
    }

    online::Config config = online::local_config(arguments->player);
    config.local = arguments->local.value_or(config.local);
    config.remote = arguments->remote.value_or(config.remote);
    // Added to the packets this player sends: with two values, each process
    // takes its own, as both players do in the simulated rollback link.
    config.conditions = arguments->options.conditions[arguments->player];
    config.seed = arguments->options.seed;
    config.settings = arguments->options.settings;
    // Rollback, or adaptive if asked for: the two methods without a server.
    if (!methods::peer_to_peer(config.settings.method)) {
        config.settings.method = methods::Method::kRollback;
    }
    std::string error;
    const auto link = online::PeerLink::open(config, error);
    if (!link) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    // Windows wakes sleeping threads every 15.6 ms by default: too coarse for
    // 16.7 ms ticks. Ask for 1 ms while the match runs.
    timeBeginPeriod(1);
    using Clock = std::chrono::steady_clock;
    const Clock::time_point opened = Clock::now();
    const auto since_opened = [&] {
        return std::chrono::duration_cast<net::Time>(Clock::now() - opened);
    };

    // Find the other player.
    while (!link->connected()) {
        link->poll(since_opened());
        if (link->refused()) {
            std::fprintf(stderr, "refused: %s\n", link->refused()->c_str());
            timeEndPeriod(1);
            return 1;
        }
        if (since_opened() > kConnectTimeout) {
            std::fprintf(stderr, "nobody answered on %s\n", net::to_string(config.remote).c_str());
            timeEndPeriod(1);
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Play. The game's clock may run at another rate than real time; the
    // network's never does.
    bots::RandomInputs bots(kBotSeed);
    app::TickClock clock;
    const Clock::time_point started = Clock::now();
    Clock::time_point previous = started;
    std::optional<Clock::time_point> finished;
    double longest_frame_ms = 0.0;
    bool silent = false;
    for (;;) {
        const Clock::time_point now = Clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous);
        longest_frame_ms = std::max(longest_frame_ms, elapsed.count() / 1e6);
        previous = now;
        link->poll(since_opened());
        const int ticks = clock.advance(
            static_cast<std::int64_t>(static_cast<double>(elapsed.count()) * arguments->clock_rate));
        for (int i = 0; i < ticks; ++i) {
            link->tick({bots.next()[arguments->player]});
        }
        const methods::RollbackPeer& peer = link->peer();
        if (!finished && peer.confirmed_tick() == sim::kMatchTicks) {
            finished = now;
        }
        if (finished && now - *finished > kLinger) {
            break;
        }
        if (since_opened() - link->last_heard() > kSilenceTimeout) {
            silent = !finished;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    timeEndPeriod(1);

    const methods::RollbackPeer& peer = link->peer();
    const methods::ClientMetrics& client = peer.metrics();
    long long replayed = 0;
    int deepest = 0;
    for (const int depth : client.rollbacks) {
        replayed += depth;
        deepest = std::max(deepest, depth);
    }
    const online::LinkMetrics& metrics = link->metrics();
    const net::Stats& impaired = link->impairment_stats();
    const net::UdpStats& udp = link->udp_stats();
    const net::Conditions& c = config.conditions;
    const std::vector<std::uint64_t>& hashes = peer.confirmed_hashes();
    std::printf("player,clock_rate,rtt_ms,loss_percent,seed,delay_ticks,rollback_limit,"
                "state_tick,confirmed_tick,final_hash,desync_tick,rollbacks,replayed_ticks,"
                "rollback_max_ticks,limit_waits,sync_waits,own_jumps,opp_jumps,"
                "opp_jump_median_px,sent,lost_added,udp_sent,udp_received,udp_ignored,"
                "udp_errors,seconds,longest_frame_ms,method,delay_end_ticks,delay_changes,"
                "game_packets,game_bytes,udp_bytes_sent\n");
    std::printf("%d,%.3f,%.0f,%d,%llu,%d,%d,%u,%u,%016llx,%u,%zu,%lld,%d,%d,%d,%d,%d,%.1f,"
                "%d,%d,%d,%d,%d,%d,%.2f,%.1f,%s,%d,%zu,%lld,%lld,%lld\n",
                arguments->player, arguments->clock_rate,
                static_cast<double>(c.latency.count()) * 2.0 / 1000.0, c.loss_percent,
                static_cast<unsigned long long>(config.seed), config.settings.input_delay_ticks,
                config.settings.rollback_limit, peer.state().tick, peer.confirmed_tick(),
                static_cast<unsigned long long>(hashes.empty() ? 0 : hashes.back()),
                peer.desync_tick().value_or(0), client.rollbacks.size(), replayed, deepest,
                client.limit_waits, client.sync_waits, metrics.own_jumps, metrics.opponent_jumps,
                median(metrics.opponent_jump_sizes), impaired.sent, impaired.lost, udp.sent,
                udp.received, udp.ignored, udp.errors,
                std::chrono::duration<double>(Clock::now() - started).count(), longest_frame_ms,
                methods::name(config.settings.method), peer.input_delay(), client.delay_changes.size(),
                static_cast<long long>(metrics.game_packets), static_cast<long long>(metrics.game_bytes),
                static_cast<long long>(udp.bytes_sent));

    if (arguments->hashes != nullptr && !write_hashes(arguments->hashes, hashes)) {
        std::fprintf(stderr, "cannot write %s\n", arguments->hashes);
        return 1;
    }
    if (silent) {
        std::fprintf(stderr, "the other player went silent before the end\n");
        return 1;
    }
    return peer.desync_tick() ? 1 : 0;
}
