#include <charconv>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "bots/random_inputs.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"

namespace {

template <typename Integer>
bool parse(std::string_view text, Integer& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

int record(const char* path, std::uint64_t seed, std::uint32_t ticks) {
    bots::RandomInputs bots(seed);
    replay::Recording recording;
    sim::State state = sim::initial_state();
    for (std::uint32_t i = 0; i < ticks; ++i) {
        const sim::Inputs inputs = bots.next();
        state = sim::step(state, inputs);
        recording.add(inputs, state);
    }
    if (!replay::save(recording, path)) {
        std::fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    std::printf("recorded %" PRIu32 " ticks, score %d-%d, final hash %016" PRIx64 "\n", ticks,
                state.players[0].score, state.players[1].score, sim::hash_state(state));
    return 0;
}

int verify(const char* path) {
    const auto recording = replay::load(path);
    if (!recording || recording->hashes.empty()) {
        std::fprintf(stderr, "%s is not a usable recording\n", path);
        return 2;
    }
    if (const auto index = replay::first_divergence(*recording)) {
        std::printf("DIVERGED at tick %zu of %zu\n", *index + 1, recording->inputs.size());
        return 1;
    }
    std::printf("identical: %zu ticks, final hash %016" PRIx64 "\n", recording->inputs.size(),
                recording->hashes.back());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::uint64_t seed = 0;
    std::uint32_t ticks = 0;
    if (argc == 5 && std::strcmp(argv[1], "record") == 0 && parse(argv[3], seed) &&
        parse(argv[4], ticks)) {
        return record(argv[2], seed, ticks);
    }
    if (argc == 3 && std::strcmp(argv[1], "verify") == 0) {
        return verify(argv[2]);
    }
    std::fprintf(stderr,
                 "usage: latency_replay_tool record <file> <seed> <ticks>\n"
                 "       latency_replay_tool verify <file>\n");
    return 2;
}
