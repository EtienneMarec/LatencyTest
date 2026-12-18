#include <doctest/doctest.h>

#include <span>

#include "protocol/messages.hpp"

TEST_CASE("an input message survives a trip through bytes") {
    protocol::InputMessage message{.tick = 123'456, .count = 3};
    message.inputs[0] = {sim::kUp | sim::kFire};
    message.inputs[1] = {sim::kUp};
    message.inputs[2] = {sim::kLeft | sim::kDown};
    const auto bytes = protocol::encode(message);
    CHECK(bytes.size() == 9);
    CHECK(protocol::decode_input(bytes) == message);

    message.count = protocol::kInputHistory;
    CHECK(protocol::encode(message).size() == 14);
    CHECK(protocol::decode_input(protocol::encode(message)) == message);
}

TEST_CASE("an input message cannot hold inputs from before the first tick") {
    protocol::InputMessage message{.tick = 2, .count = 2};
    CHECK(protocol::decode_input(protocol::encode(message)).has_value());
    message.count = 3;
    CHECK_FALSE(protocol::decode_input(protocol::encode(message)).has_value());
}

TEST_CASE("an input message holds 1 to 8 inputs") {
    // Byte 5 is the count. The encoder cannot write a wrong one: edit it by hand.
    auto bytes = protocol::encode(protocol::InputMessage{.tick = 100, .count = 1});
    bytes[5] = 0;
    bytes.pop_back();
    CHECK_FALSE(protocol::decode_input(bytes).has_value());
    bytes = protocol::encode(protocol::InputMessage{.tick = 100, .count = 8});
    bytes[5] = 9;
    bytes.push_back(0);
    CHECK_FALSE(protocol::decode_input(bytes).has_value());
}

TEST_CASE("a state message survives a trip through bytes") {
    sim::State state = sim::initial_state();
    const sim::Inputs inputs{sim::PlayerInput{sim::kFire}, sim::PlayerInput{sim::kLeft}};
    state = sim::step(state, inputs);
    const protocol::StateMessage message{.state = state, .input_ticks = {7, 9}, .inputs = inputs};
    CHECK(protocol::decode_state(protocol::encode(message)) == message);
}

TEST_CASE("unknown buttons are refused") {
    protocol::InputMessage input{.tick = 5, .count = 2};
    input.inputs[1].buttons = 0x80;
    CHECK_FALSE(protocol::decode_input(protocol::encode(input)).has_value());
    protocol::StateMessage state{.state = sim::initial_state()};
    state.inputs[1].buttons = 0x80;
    CHECK_FALSE(protocol::decode_state(protocol::encode(state)).has_value());
}

TEST_CASE("a message of one kind is not read as the other") {
    const auto input = protocol::encode(protocol::InputMessage{.tick = 1});
    const auto state = protocol::encode(protocol::StateMessage{.state = sim::initial_state()});
    CHECK_FALSE(protocol::decode_state(input).has_value());
    CHECK_FALSE(protocol::decode_input(state).has_value());
}

TEST_CASE("cut messages are refused") {
    const auto input = protocol::encode(protocol::InputMessage{.tick = 9, .count = 8});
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

TEST_CASE("a peer message survives a trip through bytes") {
    protocol::PeerMessage message{
        .tick = 70'000, .count = 2, .advantage = -3, .hash_tick = 69'990, .hash = 0x0123'4567'89AB'CDEF};
    message.inputs[0] = {sim::kDown | sim::kFire};
    message.inputs[1] = {sim::kRight};
    const auto bytes = protocol::encode(message);
    CHECK(bytes.size() == 21);
    CHECK(protocol::decode_peer(bytes) == message);

    message.count = protocol::kInputHistory;
    message.advantage = 127;
    CHECK(protocol::encode(message).size() == 27);
    CHECK(protocol::decode_peer(protocol::encode(message)) == message);
}

TEST_CASE("a peer message follows the same input rules as an input message") {
    protocol::PeerMessage message{.tick = 2, .count = 2};
    CHECK(protocol::decode_peer(protocol::encode(message)).has_value());
    message.count = 3;
    CHECK_FALSE(protocol::decode_peer(protocol::encode(message)).has_value());
    message.count = 1;
    message.inputs[0].buttons = 0x80;
    CHECK_FALSE(protocol::decode_peer(protocol::encode(message)).has_value());
}

TEST_CASE("a peer message is not read as another kind, nor cut short") {
    const auto peer = protocol::encode(protocol::PeerMessage{.tick = 9, .count = 8, .hash = 1});
    const auto input = protocol::encode(protocol::InputMessage{.tick = 9, .count = 8});
    CHECK_FALSE(protocol::decode_input(peer).has_value());
    CHECK_FALSE(protocol::decode_state(peer).has_value());
    CHECK_FALSE(protocol::decode_peer(input).has_value());
    REQUIRE(protocol::decode_peer(peer).has_value());
    for (std::size_t size = 0; size < peer.size(); ++size) {
        CHECK_FALSE(protocol::decode_peer(std::span(peer).first(size)).has_value());
    }
    auto longer = peer;
    longer.push_back(0);
    CHECK_FALSE(protocol::decode_peer(longer).has_value());
}

TEST_CASE("a hello message survives a trip through bytes, and checks the version") {
    const protocol::HelloMessage hello{
        .input_delay_ticks = 2,
        .rules = {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kCrossing}};
    auto bytes = protocol::encode(hello);
    CHECK(bytes.size() == 5);
    CHECK(protocol::decode_hello(bytes) == hello);
    CHECK_FALSE(protocol::decode_peer(bytes).has_value());
    CHECK_FALSE(protocol::decode_hello(protocol::encode(protocol::PeerMessage{.tick = 1})).has_value());
    bytes[1] = 99;  // Another protocol version.
    CHECK_FALSE(protocol::decode_hello(bytes).has_value());
    bytes = protocol::encode(hello);
    bytes.push_back(0);
    CHECK_FALSE(protocol::decode_hello(bytes).has_value());
    bytes.resize(4);
    CHECK_FALSE(protocol::decode_hello(bytes).has_value());
    bytes = protocol::encode(hello);
    bytes[4] = sim::kArenaCount;  // No such arena.
    CHECK_FALSE(protocol::decode_hello(bytes).has_value());
}
