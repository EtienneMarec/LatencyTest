#include <doctest/doctest.h>

#include "bots/random_inputs.hpp"
#include "methods/state_broadcast.hpp"

using namespace std::chrono_literals;

TEST_CASE("without latency both screens show the server's state") {
    methods::StateBroadcast game({}, 1);
    bots::RandomInputs bots(1);
    for (int i = 0; i < 200; ++i) {
        game.tick(bots.next());
        REQUIRE(game.server_state().tick == static_cast<std::uint32_t>(i + 1));
        REQUIRE(game.view(0).state() == game.server_state());
        REQUIRE(game.view(1).state() == game.server_state());
    }
}

TEST_CASE("75 ms of latency is 5 ticks on screen") {
    // 4.5 ticks, rounded up: the packet is used at the first tick after it lands.
    methods::StateBroadcast game({.latency = 75ms}, 1);
    for (int i = 0; i < 200; ++i) {
        game.tick({});
        if (i > 10) {
            REQUIRE(game.server_state().tick - game.view(0).state().tick == 5);
        }
    }
}

TEST_CASE("the screens never go back in time") {
    methods::StateBroadcast game(net::kTargetConditions, 3);
    bots::RandomInputs bots(3);
    std::uint32_t shown = 0;
    for (int i = 0; i < 3600; ++i) {
        game.tick(bots.next());
        REQUIRE(game.view(0).state().tick >= shown);
        shown = game.view(0).state().tick;
    }
    // The case did happen: late packets and duplicates were thrown away.
    CHECK(game.view(0).stale_packets() > 10);
}

TEST_CASE("the players have independent networks") {
    methods::StateBroadcast game(net::kTargetConditions, 3);
    int different = 0;
    for (int i = 0; i < 600; ++i) {
        game.tick({});
        different += game.view(0).state().tick != game.view(1).state().tick ? 1 : 0;
    }
    CHECK(different > 10);
}

TEST_CASE("once the match stops, both screens end on the server's state") {
    methods::StateBroadcast game(net::kTargetConditions, 5);
    bots::RandomInputs bots(5);
    for (int i = 0; i < 3600; ++i) {
        game.tick(bots.next());
    }
    for (int i = 0; i < 60; ++i) {
        game.idle_tick();
    }
    CHECK(game.server_state().tick == 3600);
    CHECK(game.view(0).state() == game.server_state());
    CHECK(game.view(1).state() == game.server_state());
}
