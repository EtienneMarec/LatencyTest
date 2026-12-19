#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "methods/server.hpp"

namespace {

// A message from player 0 holding the given buttons, newest first.
protocol::InputMessage message(std::uint32_t tick, std::initializer_list<std::uint8_t> buttons) {
    protocol::InputMessage result{.tick = tick, .count = static_cast<std::uint8_t>(buttons.size())};
    int i = 0;
    for (const std::uint8_t b : buttons) {
        result.inputs[i++] = {b};
    }
    return result;
}

}  // namespace

TEST_CASE("the server plays each input once, in order, after its buffer") {
    methods::Server server(2);
    // The first message holds ticks 3, 2, 1: tick 3 is played 2 ticks later.
    server.receive(0, message(3, {sim::kUp, sim::kDown, sim::kLeft}));
    CHECK(server.tick().input_ticks[0] == 1);
    CHECK(server.inputs()[0].buttons == sim::kLeft);
    CHECK(server.tick().input_ticks[0] == 2);
    CHECK(server.inputs()[0].buttons == sim::kDown);
    const protocol::StateMessage third = server.tick();
    CHECK(third.input_ticks[0] == 3);
    CHECK(third.inputs[0].buttons == sim::kUp);
    CHECK(server.metrics(0).missing_inputs == 0);
}

TEST_CASE("the buffer waits before the first input") {
    methods::Server server(2);
    server.receive(0, message(1, {sim::kUp}));
    CHECK(server.tick().input_ticks[0] == 0);
    CHECK(server.tick().input_ticks[0] == 0);
    CHECK(server.tick().input_ticks[0] == 1);
    CHECK(server.inputs()[0].buttons == sim::kUp);
    CHECK(server.metrics(0).missing_inputs == 0);
}

TEST_CASE("a missing input is replaced by the previous one, and never played") {
    methods::Server server(0);
    server.receive(0, message(1, {sim::kUp}));
    CHECK(server.tick().input_ticks[0] == 1);
    const protocol::StateMessage second = server.tick();  // Tick 2 has not arrived.
    CHECK(second.input_ticks[0] == 2);
    CHECK(second.inputs[0].buttons == sim::kUp);
    CHECK(server.metrics(0).missing_inputs == 1);
    // Too late now: tick 2 is skipped, tick 3 is played.
    server.receive(0, message(3, {sim::kFire, sim::kDown}));
    const protocol::StateMessage third = server.tick();
    CHECK(third.input_ticks[0] == 3);
    CHECK(third.inputs[0].buttons == sim::kFire);
    CHECK(server.metrics(0).missing_inputs == 1);
}

TEST_CASE("the server keeps the view tick of each input it plays") {
    methods::Server server(1);  // Ticks 1 and 2 are played on the next two ticks.
    protocol::InputMessage first = message(2, {sim::kFire, sim::kUp});
    first.view_ticks = {40, 39};
    server.receive(0, first);
    CHECK(server.played_view_tick(0) == 0);  // Nothing played yet.
    CHECK(server.tick().input_ticks[0] == 1);
    CHECK(server.played_view_tick(0) == 39);
    CHECK(server.tick().input_ticks[0] == 2);
    CHECK(server.played_view_tick(0) == 40);
    // Tick 3 missing: the copy of tick 2's input keeps its view tick.
    CHECK(server.tick().input_ticks[0] == 3);
    CHECK(server.metrics(0).missing_inputs == 1);
    CHECK(server.played_view_tick(0) == 40);
    CHECK(server.played_view_tick(1) == 0);
}

TEST_CASE("a lost packet is made up for by the history in the next one") {
    methods::Server server(1);
    server.receive(0, message(1, {sim::kUp}));
    // The packet of tick 2 is lost; tick 3's holds it.
    server.receive(0, message(3, {sim::kLeft, sim::kDown, sim::kUp}));
    const std::uint8_t expected_buttons[] = {0, sim::kUp, sim::kDown, sim::kLeft};
    for (const std::uint8_t expected : expected_buttons) {
        static_cast<void>(server.tick());
        CHECK(server.inputs()[0].buttons == expected);
    }
    CHECK(server.metrics(0).missing_inputs == 0);
}

TEST_CASE("duplicated and overtaken packets change nothing") {
    methods::Server server(0);
    server.receive(0, message(2, {sim::kUp, sim::kUp}));
    server.receive(0, message(2, {sim::kUp, sim::kUp}));
    server.receive(0, message(1, {sim::kDown}));  // Older, arrives last.
    static_cast<void>(server.tick());
    CHECK(server.inputs()[0].buttons == sim::kUp);
    CHECK(server.tick().input_ticks[0] == 3);  // Tick 3 missing: copy.
    CHECK(server.metrics(0).missing_inputs == 1);
}

TEST_CASE("the two players are independent") {
    methods::Server server(0);
    server.receive(1, message(1, {sim::kRight}));
    const protocol::StateMessage first = server.tick();
    CHECK(first.input_ticks[0] == 0);
    CHECK(first.input_ticks[1] == 1);
    CHECK(first.inputs[1].buttons == sim::kRight);
    CHECK(server.metrics(0).missing_inputs == 0);
}
