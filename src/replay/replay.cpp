#include "replay/replay.hpp"

#include <fstream>
#include <iterator>

namespace replay {

namespace {

// File layout, all integers little-endian:
//   u32 magic, u32 version, u32 tick count,
//   then per tick: u8 buttons of player 0, u8 buttons of player 1, u64 hash.
constexpr std::uint32_t kMagic = 0x5052544C;  // "LTRP"
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kHeaderBytes = 12;
constexpr std::size_t kTickBytes = 10;

void write(std::vector<char>& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFU));
    }
}

// The caller checks the size of the data first.
std::uint64_t read(const std::vector<char>& in, std::size_t& at, int bytes) {
    std::uint64_t value = 0;
    for (int i = 0; i < bytes; ++i) {
        value |= std::uint64_t{static_cast<unsigned char>(in[at++])} << (8 * i);
    }
    return value;
}

}  // namespace

void Recording::add(const sim::Inputs& tick_inputs, const sim::State& result) {
    inputs.push_back(tick_inputs);
    hashes.push_back(sim::hash_state(result));
}

std::optional<std::size_t> first_divergence(const Recording& recording) {
    sim::State state = sim::initial_state();
    for (std::size_t i = 0; i < recording.inputs.size(); ++i) {
        state = sim::step(state, recording.inputs[i]);
        if (sim::hash_state(state) != recording.hashes[i]) {
            return i;
        }
    }
    return std::nullopt;
}

bool save(const Recording& recording, const std::filesystem::path& path) {
    std::vector<char> data;
    data.reserve(kHeaderBytes + recording.inputs.size() * kTickBytes);
    write(data, kMagic, 4);
    write(data, kVersion, 4);
    write(data, recording.inputs.size(), 4);
    for (std::size_t i = 0; i < recording.inputs.size(); ++i) {
        write(data, recording.inputs[i][0].buttons, 1);
        write(data, recording.inputs[i][1].buttons, 1);
        write(data, recording.hashes[i], 8);
    }

    std::ofstream file(path, std::ios::binary);
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    file.close();
    return file.good();
}

std::optional<Recording> load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<char> data{std::istreambuf_iterator<char>(file), {}};
    if (data.size() < kHeaderBytes) {
        return std::nullopt;
    }

    std::size_t at = 0;
    const bool known = read(data, at, 4) == kMagic && read(data, at, 4) == kVersion;
    const std::uint64_t ticks = read(data, at, 4);
    if (!known || data.size() != kHeaderBytes + ticks * kTickBytes) {
        return std::nullopt;
    }

    Recording recording;
    for (std::uint64_t i = 0; i < ticks; ++i) {
        sim::Inputs inputs;
        for (sim::PlayerInput& input : inputs) {
            input.buttons = static_cast<std::uint8_t>(read(data, at, 1));
        }
        recording.inputs.push_back(inputs);
        recording.hashes.push_back(read(data, at, 8));
    }
    return recording;
}

}  // namespace replay
