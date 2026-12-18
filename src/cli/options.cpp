#include "cli/options.hpp"

#include <charconv>
#include <string_view>

namespace cli {

namespace {

template <typename Integer>
bool parse(std::string_view text, Integer max, Integer& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= 0 && value <= max;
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
        int milliseconds = 0;
        bool ok = false;
        if (name == "--rtt") {
            ok = parse(text, kMaxMilliseconds, milliseconds);
            options.conditions.latency = net::Time{milliseconds * 1000 / 2};
        } else if (name == "--jitter") {
            ok = parse(text, kMaxMilliseconds, milliseconds);
            options.conditions.jitter = net::Time{milliseconds * 1000};
        } else if (name == "--loss") {
            ok = parse(text, 100, options.conditions.loss_percent);
        } else if (name == "--duplicate") {
            ok = parse(text, 100, options.conditions.duplicate_percent);
        } else if (name == "--reorder") {
            ok = parse(text, 100, options.conditions.reorder_percent);
        } else if (name == "--seed") {
            ok = parse(text, UINT64_MAX, options.seed);
        } else if (name == "--buffer") {
            ok = parse(text, 60, options.settings.buffer_ticks);
        } else if (name == "--interp") {
            ok = parse(text, 60, options.settings.interpolation_ticks);
        } else if (name == "--method") {
            ok = text == "naive" || text == "prediction" || text == "rollback";
            options.settings.method = text == "naive"        ? methods::Method::kNaive
                                      : text == "prediction" ? methods::Method::kPrediction
                                                             : methods::Method::kRollback;
        } else if (name == "--delay") {
            ok = parse(text, 10, options.settings.input_delay_ticks);
        } else if (name == "--limit") {
            ok = parse(text, methods::kMaxRollbackLimit, options.settings.rollback_limit) &&
                 options.settings.rollback_limit >= 1;
        } else if (name == "--sync") {
            ok = text == "on" || text == "off";
            options.settings.time_sync = text == "on";
        } else if (name == "--late") {
            ok = parse(text, 600, options.settings.late_start_ticks);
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
