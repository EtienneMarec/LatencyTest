#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "methods/settings.hpp"
#include "net/simulated_network.hpp"

namespace cli {

struct Options {
    net::Conditions conditions = net::kTargetConditions;
    std::uint64_t seed = 1;
    methods::Settings settings;
};

inline constexpr const char* kUsage =
    "options, with their default:\n"
    "  --rtt 150        round trip in ms, split evenly between both directions\n"
    "  --jitter 10      each packet takes up to this many ms more or less\n"
    "  --loss 5         percentage of packets lost\n"
    "  --duplicate 1    percentage of packets received twice\n"
    "  --reorder 1      percentage of packets held back 50 ms\n"
    "  --seed 1         same seed, same luck\n"
    "  --buffer 2       ticks the server keeps inputs before playing them\n"
    "  --method prediction  naive or prediction\n"
    "  --interp 2       prediction: ticks the opponent is shown behind the newest state\n"
    "  --bullets own    prediction: bullets shown in the present: own, or all\n";

// Reads "--name value" pairs. Returns nothing if any of them is wrong.
[[nodiscard]] std::optional<Options> parse_options(std::span<const char* const> arguments);

}  // namespace cli
