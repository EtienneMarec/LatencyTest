#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include "sim/sim.hpp"

namespace replay {

// A game from its initial state: its rules, the inputs of every tick, and the hash of the
// state each tick produced. The inputs are enough to play it again; the hashes
// tell which tick went wrong, not merely that something did.
struct Recording {
    sim::Rules rules{};
    std::vector<sim::Inputs> inputs;
    std::vector<std::uint64_t> hashes;

    void add(const sim::Inputs& tick_inputs, const sim::State& result);

    bool operator==(const Recording&) const = default;
};

// Plays the recording again. Returns the index of the first tick whose hash
// differs, or nothing when the whole game matches.
[[nodiscard]] std::optional<std::size_t> first_divergence(const Recording& recording);

[[nodiscard]] bool save(const Recording& recording, const std::filesystem::path& path);

// Returns nothing if the file is missing, truncated or not a recording.
[[nodiscard]] std::optional<Recording> load(const std::filesystem::path& path);

}  // namespace replay
