#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <utility>

#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

using namespace std::chrono_literals;

namespace {

constexpr methods::Method kMethods[] = {methods::Method::kNaive, methods::Method::kPrediction,
                                        methods::Method::kRollback};

// A whole match of random bots, traced from its first tick to its last, then
// 2 s more for the last packets to arrive.
std::unique_ptr<methods::Session> traced_match(const net::Conditions& conditions,
                                               methods::Method method, bool traced = true) {
    auto game = std::make_unique<methods::Session>(conditions, 4,
                                                   methods::Settings{.method = method});
    if (traced) {
        game->trace(1, sim::kMatchTicks * 2);
    }
    bots::RandomInputs bots(4);
    while (!sim::match_over(game->true_state())) {
        game->tick(bots.next());
    }
    for (int i = 0; i < 120; ++i) {
        game->tick({});
    }
    return game;
}

// Every packet sent so far, by the network's own count, on both players'
// links. Losses and copies are decided when a packet is sent.
net::Stats network_count(const methods::Session& game) {
    net::Stats total;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        for (const net::Stats& stats : {game.stats_to_server(player), game.stats_to_client(player)}) {
            total.sent += stats.sent;
            total.lost += stats.lost;
            total.duplicated += stats.duplicated;
        }
        if (game.settings().method == methods::Method::kRollback) {
            break;  // One link each way: player 0's two counts are both of them.
        }
    }
    return total;
}

// 1,000 ticks traced, the network's count then, and 2 s more untraced for the
// last packets to arrive.
std::pair<std::unique_ptr<methods::Session>, net::Stats> traced_ticks(
    const net::Conditions& conditions, methods::Method method) {
    auto game = std::make_unique<methods::Session>(conditions, 4,
                                                   methods::Settings{.method = method});
    game->trace(1, 1000);
    bots::RandomInputs bots(4);
    for (int tick = 1; tick <= 1000; ++tick) {
        game->tick(bots.next());
    }
    const net::Stats count = network_count(*game);
    for (int tick = 0; tick < 120; ++tick) {
        game->tick(bots.next());
    }
    return {std::move(game), count};
}

}  // namespace

TEST_CASE("on a perfect network, every traced packet arrives once, after its latency") {
    const net::Conditions perfect{.latency = 50ms};
    for (const methods::Method method : kMethods) {
        CAPTURE(static_cast<int>(method));
        const auto [game, count] = traced_ticks(perfect, method);
        const methods::Trace& trace = game->traced();
        CHECK(static_cast<int>(trace.packets.size()) == count.sent);
        REQUIRE(trace.packets.size() > 1000);
        for (const methods::TracedPacket& packet : trace.packets) {
            REQUIRE(packet.received_ticks.size() == 1);
            CHECK(packet.received_ticks[0] - packet.sent_tick == 3);  // 50 ms.
            CHECK(packet.first_tick <= packet.last_tick);
            CHECK(packet.from != packet.to);
        }
    }
}

TEST_CASE("the trace's lost and copied packets are the network's") {
    net::Conditions copying = net::kTargetConditions;
    copying.duplicate_percent = 20;
    for (const methods::Method method : kMethods) {
        CAPTURE(static_cast<int>(method));
        const auto [game, count] = traced_ticks(copying, method);
        int lost = 0;
        int copied = 0;
        for (const methods::TracedPacket& packet : game->traced().packets) {
            lost += packet.received_ticks.empty() ? 1 : 0;
            copied += packet.received_ticks.size() == 2 ? 1 : 0;
        }
        CHECK(static_cast<int>(game->traced().packets.size()) == count.sent);
        CHECK(lost == count.lost);
        CHECK(copied == count.duplicated);
        CHECK(copied > 50);
    }
}

TEST_CASE("tracing changes nothing in the match") {
    for (const methods::Method method : kMethods) {
        CAPTURE(static_cast<int>(method));
        const auto traced = traced_match(net::kTargetConditions, method);
        const auto plain = traced_match(net::kTargetConditions, method, false);
        CHECK(plain->traced().packets.empty());
        CHECK(sim::hash_state(traced->true_state()) == sim::hash_state(plain->true_state()));
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CHECK(sim::hash_state(traced->screen(player)) == sim::hash_state(plain->screen(player)));
        }
    }
}

TEST_CASE("only the packets sent in the traced ticks are kept, and each screen once a tick") {
    methods::Session game(net::kTargetConditions, 4, {.method = methods::Method::kPrediction});
    game.trace(100, 109);
    bots::RandomInputs bots(4);
    for (int tick = 1; tick <= 200; ++tick) {
        game.tick(bots.next());
    }
    const methods::Trace& trace = game.traced();
    // Each tick: two clients send their keys, the server a state to each.
    CHECK(trace.packets.size() == 40);
    for (const methods::TracedPacket& packet : trace.packets) {
        CHECK(packet.sent_tick >= 100);
        CHECK(packet.sent_tick <= 109);
        for (const std::uint32_t received : packet.received_ticks) {
            CHECK(received > packet.sent_tick);
        }
    }
    REQUIRE(trace.screens.size() == 20);
    CHECK(trace.screens.front().tick == 100);
    CHECK(trace.screens.back().tick == 109);
}
