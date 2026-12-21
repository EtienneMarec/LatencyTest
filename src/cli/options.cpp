#include "cli/options.hpp"

#include <charconv>
#include <iterator>
#include <string_view>

#include "methods/server.hpp"
#include "protocol/messages.hpp"

namespace cli {

namespace {

template <typename Integer>
bool parse(std::string_view text, Integer max, Integer& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= 0 && value <= max;
}

// "a" or "a,b": the value of each player. Each from 0 to max.
bool parse_pair(std::string_view text, int max, std::array<int, 2>& values) {
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos) {
        return parse(text, max, values[0]) && parse(text, max, values[1]);
    }
    return parse(text.substr(0, comma), max, values[0]) &&
           parse(text.substr(comma + 1), max, values[1]);
}

}  // namespace

std::optional<Options> parse_options(std::span<const char* const> arguments) {
    if (arguments.size() % 2 != 0) {
        return std::nullopt;
    }
    constexpr int kMaxMilliseconds = 10'000;
    Options options;
    for (std::size_t i = 0; i < arguments.size(); i += 2) {
        const std::string_view name = arguments[i];
        const std::string_view text = arguments[i + 1];
        std::array<int, 2> values{};
        bool ok = false;
        const auto each = [&](int max, auto set) {
            ok = parse_pair(text, max, values);
            for (int player = 0; player < 2; ++player) {
                set(options.conditions[player], values[player]);
            }
        };
        if (name == "--rtt") {
            each(kMaxMilliseconds, [](net::Conditions& c, int ms) { c.latency = net::Time{ms * 1000 / 2}; });
        } else if (name == "--jitter") {
            each(kMaxMilliseconds, [](net::Conditions& c, int ms) { c.jitter = net::Time{ms * 1000}; });
        } else if (name == "--loss") {
            each(100, [](net::Conditions& c, int percent) { c.loss_percent = percent; });
        } else if (name == "--duplicate") {
            each(100, [](net::Conditions& c, int percent) { c.duplicate_percent = percent; });
        } else if (name == "--reorder") {
            each(100, [](net::Conditions& c, int percent) { c.reorder_percent = percent; });
        } else if (name == "--burst") {
            each(100, [](net::Conditions& c, int packets) { c.burst_packets = packets; });
            ok = ok && values[0] >= 1 && values[1] >= 1;
        } else if (name == "--spike-every") {
            each(60'000, [](net::Conditions& c, int ms) { c.spike_every = net::Time{ms * 1000}; });
        } else if (name == "--spike-length") {
            each(kMaxMilliseconds, [](net::Conditions& c, int ms) { c.spike_length = net::Time{ms * 1000}; });
        } else if (name == "--rtt-change") {
            // "<ms>@<s>" or "<ms>,<ms>@<s>": the new round trip from that
            // second on, the same second for both players.
            const std::size_t at = text.find('@');
            int second = 0;
            ok = at != std::string_view::npos && parse_pair(text.substr(0, at), kMaxMilliseconds, values) &&
                 parse(text.substr(at + 1), 3600, second) && second >= 1;
            for (int player = 0; player < 2 && ok; ++player) {
                options.conditions[player].change_at = net::Time{std::int64_t{second} * 1'000'000};
                options.conditions[player].changed_latency = net::Time{values[player] * 1000 / 2};
            }
        } else if (name == "--seed") {
            ok = parse(text, UINT64_MAX, options.seed);
        } else if (name == "--buffer") {
            ok = parse(text, 60, options.settings.buffer_ticks);
        } else if (name == "--interp") {
            ok = parse(text, 60, options.settings.interpolation_ticks);
        } else if (name == "--method") {
            ok = text == "naive" || text == "prediction" || text == "rollback" || text == "adaptive";
            options.settings.method = text == "naive"        ? methods::Method::kNaive
                                      : text == "prediction" ? methods::Method::kPrediction
                                      : text == "adaptive"   ? methods::Method::kAdaptive
                                                             : methods::Method::kRollback;
        } else if (name == "--delay") {
            ok = parse(text, 10, options.settings.input_delay_ticks);
        } else if (name == "--guess-budget") {
            ok = parse(text, methods::kMaxAdaptiveDelay, options.settings.guess_budget_ticks);
        } else if (name == "--smooth") {
            ok = parse(text, 30, options.settings.smooth_ticks);
        } else if (name == "--adapt") {
            ok = text == "once" || text == "follow";
            options.settings.adapt = text == "follow" ? methods::Adapt::kFollow : methods::Adapt::kOnce;
        } else if (name == "--pace") {
            ok = text == "once" || text == "follow";
            options.settings.pace = text == "follow" ? methods::Pace::kFollow : methods::Pace::kOnce;
        } else if (name == "--history") {
            ok = parse(text, protocol::kInputHistory, options.settings.input_history_ticks) &&
                 options.settings.input_history_ticks >= 1;
        } else if (name == "--limit") {
            ok = parse(text, methods::kMaxRollbackLimit, options.settings.rollback_limit) &&
                 options.settings.rollback_limit >= 1;
        } else if (name == "--sync") {
            ok = text == "on" || text == "off";
            options.settings.time_sync = text == "on";
        } else if (name == "--late") {
            ok = parse(text, 600, options.settings.late_start_ticks);
        } else if (name == "--weapon") {
            ok = text == "bullets" || text == "hitscan";
            options.settings.rules.weapon = text == "hitscan" ? sim::Weapon::kHitscan : sim::Weapon::kBullets;
        } else if (name == "--arena") {
            constexpr std::string_view kArenas[] = {"open", "walls", "peek", "crossing"};
            static_assert(std::size(kArenas) == sim::kArenaCount);
            for (int arena = 0; arena < sim::kArenaCount; ++arena) {
                if (text == kArenas[arena]) {
                    ok = true;
                    options.settings.rules.arena = static_cast<sim::Arena>(arena);
                }
            }
        } else if (name == "--hit-rule") {
            ok = text == "present" || text == "rewind" || text == "claim" || text == "threshold" ||
                 text == "per_shot";
            options.settings.hit_rule = text == "rewind"      ? methods::HitRule::kRewind
                                        : text == "claim"     ? methods::HitRule::kClaim
                                        : text == "threshold" ? methods::HitRule::kThreshold
                                        : text == "per_shot"  ? methods::HitRule::kPerShot
                                                              : methods::HitRule::kPresent;
        } else if (name == "--claim-tolerance") {
            ok = parse(text, 960, options.settings.claim.tolerance_px);
        } else if (name == "--trade-window") {
            // Judged against the server's kept states, like the claim itself.
            constexpr int kMaxMs = (methods::Server::kKeptStates - 1) * 1000 / sim::kTicksPerSecond;
            int ms = 0;
            ok = parse(text, kMaxMs, ms);
            options.settings.claim.trade_window_ticks = ms * sim::kTicksPerSecond / 1000;
        } else if (name == "--rewind-limit") {
            // The server keeps kKeptStates states, the newest included.
            constexpr int kMaxMs = (methods::Server::kKeptStates - 1) * 1000 / sim::kTicksPerSecond;
            int ms = 0;
            ok = parse(text, kMaxMs, ms);
            options.settings.rewind_limit_ticks = ms * sim::kTicksPerSecond / 1000;
        } else if (name == "--rewind-threshold") {
            int ms = 0;
            ok = parse(text, kMaxMilliseconds, ms);
            options.settings.rewind_threshold_ticks = ms * sim::kTicksPerSecond / 1000;
        } else if (name == "--bullets") {
            ok = text == "own" || text == "all";
            options.settings.bullets =
                text == "all" ? methods::BulletView::kAllPredicted : methods::BulletView::kOwnPredicted;
        }
        if (!ok) {
            return std::nullopt;
        }
    }
    return options;
}

}  // namespace cli
