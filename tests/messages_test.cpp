#include <doctest/doctest.h>

#include <span>

#include "protocol/messages.hpp"

TEST_CASE("an input message survives a trip through bytes") {
    const protocol::InputMessage message{.tick = 123'456, .input = {sim::kUp | sim::kFire}};
    const auto bytes = protocol::encode(message);
    CHECK(bytes.size() == 6);
    CHECK(protocol::decode_input(bytes) == message);
}

TEST_CASE("a state message survives a trip through bytes") {
    sim::State state = sim::initial_state();
    state = sim::step(state, {sim::PlayerInput{sim::kFire}, sim::PlayerInput{sim::kLeft}});
    const protocol::StateMessage message{.state = state, .input_ticks = {7, 9}};
    CHECK(protocol::decode_state(protocol::encode(message)) == message);
}

TEST_CASE("a message of one kind is not read as the other") {
    const auto input = protocol::encode(protocol::InputMessage{.tick = 1, .input = {}});
    const auto state = protocol::encode(protocol::StateMessage{.state = sim::initial_state()});
    CHECK_FALSE(protocol::decode_state(input).has_value());
    CHECK_FALSE(protocol::decode_input(state).has_value());
}

TEST_CASE("cut messages are refused") {
    const auto input = protocol::encode(protocol::InputMessage{.tick = 1, .input = {}});
    const auto state = protocol::encode(protocol::StateMessage{.state = sim::initial_state()});
    REQUIRE(protocol::decode_input(input).has_value());
    REQUIRE(protocol::decode_state(state).has_value());
    for (std::size_t size = 0; size < input.size(); ++size) {
        CHECK_FALSE(protocol::decode_input(std::span(input).first(size)).has_value());
    }
    for (std::size_t size = 0; size < state.size(); ++size) {
        CHECK_FALSE(protocol::decode_state(std::span(state).first(size)).has_value());
    }
}
