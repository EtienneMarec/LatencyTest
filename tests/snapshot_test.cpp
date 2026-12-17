#include <doctest/doctest.h>

#include <algorithm>
#include <span>

#include "bots/random_inputs.hpp"
#include "protocol/snapshot.hpp"
#include "sim/sim.hpp"

TEST_CASE("a state survives a trip through bytes, for a whole game") {
    bots::RandomInputs bots(2026);
    sim::State state = sim::initial_state();
    std::size_t largest = 0;
    for (int i = 0; i < 3600; ++i) {
        const auto bytes = protocol::encode(state);
        largest = std::max(largest, bytes.size());
        REQUIRE(protocol::decode(bytes) == state);
        state = sim::step(state, bots.next());
    }
    // Well under the ~1200 bytes that fit in one internet packet.
    CHECK(largest > 32);
    CHECK(largest <= 288);
}

TEST_CASE("damaged bytes are refused") {
    sim::State state = sim::initial_state();
    state = sim::step(state, {sim::PlayerInput{sim::kFire}, sim::PlayerInput{}});
    auto bytes = protocol::encode(state);
    REQUIRE(protocol::decode(bytes).has_value());

    for (std::size_t size = 0; size < bytes.size(); ++size) {
        CHECK_FALSE(protocol::decode(std::span(bytes).first(size)).has_value());
    }
    bytes.push_back(0);
    CHECK_FALSE(protocol::decode(bytes).has_value());
}
