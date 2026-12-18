#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>

#include "bots/random_inputs.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"
#include "util/random.hpp"

namespace {

replay::Recording record_bots(std::uint64_t seed, int ticks, sim::Rules rules = {}) {
    bots::RandomInputs bots(seed);
    replay::Recording recording;
    recording.rules = rules;
    sim::State state = sim::initial_state(rules);
    for (int i = 0; i < ticks; ++i) {
        const sim::Inputs inputs = bots.next();
        state = sim::step(state, inputs);
        recording.add(inputs, state);
    }
    return recording;
}

// A file deleted when the test ends.
struct TemporaryFile {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / "latency_replay_test.bin";
    ~TemporaryFile() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
};

}  // namespace

TEST_CASE("the random generator matches the published SplitMix64 sequence") {
    util::Random random(0);
    CHECK(random.next() == 0xE220A8397B1DCDAFU);
    CHECK(random.next() == 0x6E789E6AA1B965F4U);
    CHECK(random.next() == 0x06C45D188009454FU);
}

TEST_CASE("the same seed gives the same game, another seed another game") {
    CHECK(record_bots(1, 500) == record_bots(1, 500));
    CHECK(record_bots(1, 500).hashes.back() != record_bots(2, 500).hashes.back());
}

TEST_CASE("10,000 ticks replay to the same hashes") {
    const replay::Recording recording = record_bots(2026, 10'000);

    REQUIRE(recording.inputs.size() == 10'000);
    REQUIRE(recording.hashes.size() == 10'000);
    CHECK_FALSE(replay::first_divergence(recording).has_value());
}

TEST_CASE("the 10,000-tick game exercises the rules") {
    // Otherwise the proof above could pass on a game where nothing happens.
    sim::State state = sim::initial_state();
    int wall_ticks = 0;
    int shots = 0;
    for (const sim::Inputs& inputs : record_bots(2026, 10'000).inputs) {
        state = sim::step(state, inputs);
        for (const sim::Player& player : state.players) {
            wall_ticks += player.position.y == sim::kPlayerRadius ? 1 : 0;
            shots += player.cooldown == sim::kFireCooldownTicks ? 1 : 0;
        }
    }
    CHECK(wall_ticks > 100);
    CHECK(shots > 100);
    CHECK(state.players[0].score > 5);
    CHECK(state.players[1].score > 5);
}

TEST_CASE("the game is the same for every compiler and configuration") {
    // Recorded once. Change it only when the rules change on purpose.
    CHECK(record_bots(2026, 10'000).hashes.back() == 0xF752E3B761676A38U);
}

TEST_CASE("a divergence is reported at the exact tick") {
    replay::Recording recording;
    sim::State state = sim::initial_state();
    for (int i = 0; i < 100; ++i) {
        state = sim::step(state, sim::Inputs{});
        recording.add(sim::Inputs{}, state);
    }
    REQUIRE_FALSE(replay::first_divergence(recording).has_value());

    recording.inputs[37][1].buttons = sim::kUp;

    CHECK(replay::first_divergence(recording) == std::size_t{37});
}

TEST_CASE("a recording survives a round trip through a file") {
    const TemporaryFile file;
    const replay::Recording recording = record_bots(7, 300);

    REQUIRE(replay::save(recording, file.path));

    CHECK(replay::load(file.path) == recording);
}

TEST_CASE("a recording keeps its rules, and is replayed with them") {
    const TemporaryFile file;
    const sim::Rules rules{.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kWalls};
    replay::Recording recording = record_bots(7, 300, rules);
    REQUIRE(replay::save(recording, file.path));
    const auto loaded = replay::load(file.path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->rules == rules);
    CHECK_FALSE(replay::first_divergence(*loaded).has_value());

    recording.rules = {};  // The same keys in another game: the hashes differ at once.
    CHECK(replay::first_divergence(recording) == std::size_t{0});
}

TEST_CASE("a recording keeps the aim") {
    const TemporaryFile file;
    replay::Recording recording = record_bots(7, 10);
    recording.inputs[3][0].aim_x = -127;
    recording.inputs[4][1].aim_y = 55;
    REQUIRE(replay::save(recording, file.path));
    CHECK(replay::load(file.path) == recording);
}

TEST_CASE("damaged or missing files are refused") {
    const TemporaryFile file;
    CHECK_FALSE(replay::load(file.path).has_value());

    REQUIRE(replay::save(record_bots(7, 300), file.path));
    std::filesystem::resize_file(file.path, std::filesystem::file_size(file.path) - 1);
    CHECK_FALSE(replay::load(file.path).has_value());

    std::ofstream(file.path, std::ios::binary) << "not a recording, but long enough";
    CHECK_FALSE(replay::load(file.path).has_value());
}
