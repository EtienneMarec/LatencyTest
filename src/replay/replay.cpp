#include "replay/replay.hpp"

#include <fstream>
#include <iterator>

#include "util/bytes.hpp"

namespace replay {

namespace {

// File layout, all integers little-endian:
//   u32 magic, u32 version, u8 weapon, u8 arena, u32 tick count,
//   then per tick: u8 buttons of player 0, u8 buttons of player 1, u64 hash.
// Version 1 had no rules. Older versions are refused, not converted.
constexpr std::uint32_t kMagic = 0x5052544C;  // "LTRP"
constexpr std::uint32_t kVersion = 2;
constexpr std::size_t kTickBytes = 10;

}  // namespace

void Recording::add(const sim::Inputs& tick_inputs, const sim::State& result) {
    inputs.push_back(tick_inputs);
    hashes.push_back(sim::hash_state(result));
}

std::optional<std::size_t> first_divergence(const Recording& recording) {
    sim::State state = sim::initial_state(recording.rules);
    for (std::size_t i = 0; i < recording.inputs.size(); ++i) {
        state = sim::step(state, recording.inputs[i]);
        if (sim::hash_state(state) != recording.hashes[i]) {
            return i;
        }
    }
    return std::nullopt;
}

bool save(const Recording& recording, const std::filesystem::path& path) {
    util::ByteWriter data;
    data.u32(kMagic);
    data.u32(kVersion);
    data.u8(static_cast<std::uint8_t>(recording.rules.weapon));
    data.u8(static_cast<std::uint8_t>(recording.rules.arena));
    data.u32(static_cast<std::uint32_t>(recording.inputs.size()));
    for (std::size_t i = 0; i < recording.inputs.size(); ++i) {
        data.u8(recording.inputs[i][0].buttons);
        data.u8(recording.inputs[i][1].buttons);
        data.u64(recording.hashes[i]);
    }

    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.bytes().data()),
               static_cast<std::streamsize>(data.bytes().size()));
    file.close();
    return file.good();
}

std::optional<Recording> load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};

    util::ByteReader data(bytes);
    const bool known = data.u32() == kMagic && data.u32() == kVersion;
    const std::uint8_t weapon = data.u8();
    const std::uint8_t arena = data.u8();
    const std::uint64_t ticks = data.u32();
    if (!known || weapon >= sim::kWeaponCount || arena >= sim::kArenaCount ||
        data.remaining() != ticks * kTickBytes) {
        return std::nullopt;
    }

    Recording recording;
    recording.rules = {static_cast<sim::Weapon>(weapon), static_cast<sim::Arena>(arena)};
    for (std::uint64_t i = 0; i < ticks; ++i) {
        sim::Inputs inputs;
        for (sim::PlayerInput& input : inputs) {
            input.buttons = data.u8();
        }
        recording.inputs.push_back(inputs);
        recording.hashes.push_back(data.u64());
    }
    return recording;
}

}  // namespace replay
