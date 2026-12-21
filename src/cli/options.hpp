#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include "methods/settings.hpp"
#include "net/simulated_network.hpp"

namespace cli {

struct Options {
    // One per player: conditions[N] is player N's network. Equal unless an
    // option is given two values.
    std::array<net::Conditions, 2> conditions{net::kTargetConditions, net::kTargetConditions};
    std::uint64_t seed = 1;
    methods::Settings settings;
};

inline constexpr const char* kUsage =
    "options, with their default (the nine network options take one value for\n"
    "both players, or two separated by a comma, player 1's first: --rtt 30,200):\n"
    "  --rtt 150        round trip in ms, split evenly between both directions\n"
    "  --jitter 10      each packet takes up to this many ms more or less\n"
    "  --loss 5         percentage of packets lost\n"
    "  --duplicate 1    percentage of packets received twice\n"
    "  --reorder 1      percentage of packets held back 50 ms\n"
    "  --burst 1        mean run of lost packets, 1 to 100 (1: each lost on its own)\n"
    "  --spike-every 0  ms between the starts of two stalls of the link, on average\n"
    "  --spike-length 0 ms a stall lasts: packets sent during it leave at its end\n"
    "  --rtt-change off <ms>@<s>: the round trip becomes <ms> from second <s> on;\n"
    "                   packets on their way keep their arrival (--rtt-change 50@20)\n"
    "  --seed 1         same seed, same luck\n"
    "  --buffer 2       ticks the server keeps inputs before playing them\n"
    "  --method prediction  naive, prediction, rollback or adaptive (rollback whose\n"
    "                   input delay follows the round trip)\n"
    "  --interp 3       prediction: ticks the opponent is shown behind the newest state\n"
    "  --bullets all    prediction: bullets shown in the present: all, or own\n"
    "  --hit-rule present  prediction: instant shots judged on the server's present,\n"
    "                   rewind: on the opponent the shooter saw, claim: the\n"
    "                   shooter's screen says hit or miss, checked on the server,\n"
    "                   threshold: rewind for a player whose ping is low enough,\n"
    "                   or per_shot: rewind unless the target was behind cover\n"
    "                   on their own screen\n"
    "  --rewind-limit 200  rewind: oldest screen honoured, in ms (whole ticks), up to 1050\n"
    "  --rewind-threshold 140  threshold: longest round trip compensated, in ms (whole ticks)\n"
    "  --claim-tolerance 8  claim: px the opponent claimed may be from the server's past\n"
    "  --trade-window 75  claim: ms after their death a shooter's claimed hit still scores\n"
    "  --delay 2        rollback: ticks between a key press and the tick it is played at\n"
    "  --limit 8        rollback: most ticks played with guessed keys, 1 to 30\n"
    "  --late 0         rollback: ticks player 2 starts after player 1\n"
    "  --sync on        rollback: a player ahead of the other waits for it: on, or off\n"
    "  --guess-budget 5 adaptive: ticks of the opponent's keys guessed; the input\n"
    "                   delay is the one-way trip minus this, 0 to 6, set at round\n"
    "                   starts (--delay is the first one)\n"
    "  --smooth 3       adaptive: ticks the opponent glides over after a correction\n"
    "                   (0: they jump, as with rollback)\n"
    "  --adapt once     adaptive, slow bullets: delay chosen once after a second, or\n"
    "                   follow: looked at again every second\n"
    "  --pace once      naive and prediction: the server keeps the pace of the first\n"
    "                   keys, or follow: late keys wait, early ones skip a repeat;\n"
    "                   prediction shows the opponent by the same rule\n"
    "  --history 8      ticks of keys each key message carries, 1 to 8\n"
    "  --weapon bullets slow bullets, or hitscan: an instant shot along the aim\n"
    "  --arena open     open, walls, peek (one corner) or crossing (an open lane)\n";

// Whether both players have the same network.
[[nodiscard]] inline bool same_network(const Options& options) {
    const auto& [a, b] = options.conditions;
    return a == b;
}

// Reads "--name value" pairs. Returns nothing if any of them is wrong.
[[nodiscard]] std::optional<Options> parse_options(std::span<const char* const> arguments);

}  // namespace cli
