#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "net/simulated_network.hpp"

namespace cli {

struct NetworkOptions {
    net::Conditions conditions = net::kTargetConditions;
    std::uint64_t seed = 1;
};

inline constexpr const char* kNetworkUsage =
    "network options, with their default:\n"
    "  --rtt 150        round trip in ms, split evenly between both directions\n"
    "  --jitter 10      each packet takes up to this many ms more or less\n"
    "  --loss 5         percentage of packets lost\n"
    "  --duplicate 1    percentage of packets received twice\n"
    "  --reorder 1      percentage of packets held back 50 ms\n"
    "  --seed 1         same seed, same luck\n";

// Reads "--name value" pairs. Returns nothing if any of them is wrong.
[[nodiscard]] std::optional<NetworkOptions> parse_network_options(
    std::span<const char* const> arguments);

}  // namespace cli
