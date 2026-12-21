#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>

#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

namespace {

constexpr int kServer = methods::Session::kServerMachine;

// A whole match, then 2 s more for the last packets.
void play(methods::Session& game, const sim::Inputs& keys) {
    while (!sim::match_over(game.true_state())) {
        game.tick(keys);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(keys);
    }
}

void play_random(methods::Session& game, std::uint64_t seed) {
    bots::RandomInputs random(seed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.true_state())) {
        pressed = random.next();
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

// Both players hold right and never fire: no message carries a claim.
constexpr sim::Inputs kRight{sim::PlayerInput{.buttons = sim::kRight},
                             sim::PlayerInput{.buttons = sim::kRight}};

}  // namespace

// The sizes below come from the layouts in protocol/messages.cpp, worked out
// by hand: keys to the server are 10 bytes and 7 a tick of keys (3 for the
// keys, 4 for the view tick); a peer's keys are 24 bytes and 3 a tick, with
// nothing sent again on a perfect network. The trace gives how many ticks of
// keys each packet carried.
TEST_CASE("the bytes counted are the sizes of the messages sent") {
    SUBCASE("naive: keys to the server") {
        methods::Session game(net::Conditions{}, 1, {.method = methods::Method::kNaive});
        game.trace(1, 100'000);
        play(game, kRight);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            std::int64_t packets = 0;
            std::int64_t bytes = 0;
            std::int64_t largest = 0;
            std::int64_t states = 0;
            for (const methods::TracedPacket& packet : game.traced().packets) {
                if (packet.kind == 'i' && packet.from == player) {
                    ++packets;
                    const std::int64_t size =
                        10 + 7 * static_cast<std::int64_t>(packet.last_tick - packet.first_tick + 1);
                    bytes += size;
                    largest = std::max(largest, size);
                }
                if (packet.kind == 's' && packet.to == player) {
                    ++states;
                }
            }
            CAPTURE(player);
            CHECK(packets > 3600);
            CHECK(largest == 10 + 7 * protocol::kInputHistory);
            CHECK(game.traffic(player, kServer) ==
                  methods::Traffic{.packets = packets, .bytes = bytes, .largest = largest});
            CHECK(game.traffic(player, kServer).wire_bytes() == bytes + 28 * packets);
            CHECK(game.traffic(kServer, player).packets == states);
        }
    }
    SUBCASE("rollback: keys to the other peer") {
        methods::Session game(net::Conditions{}, 1,
                              {.method = methods::Method::kRollback, .input_delay_ticks = 2});
        game.trace(1, 100'000);
        play(game, kRight);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            std::int64_t packets = 0;
            std::int64_t bytes = 0;
            std::int64_t largest = 0;
            for (const methods::TracedPacket& packet : game.traced().packets) {
                if (packet.kind == 'p' && packet.from == player) {
                    ++packets;
                    const std::int64_t size =
                        24 + 3 * static_cast<std::int64_t>(packet.last_tick - packet.first_tick + 1);
                    bytes += size;
                    largest = std::max(largest, size);
                }
            }
            CAPTURE(player);
            CHECK(packets > 3600);
            CHECK(largest == 24 + 3 * protocol::kInputHistory);
            CHECK(game.traffic(player, 1 - player) ==
                  methods::Traffic{.packets = packets, .bytes = bytes, .largest = largest});
            CHECK(game.traffic(player, kServer) == methods::Traffic{});
            CHECK(game.traffic(kServer, player) == methods::Traffic{});
        }
    }
}

TEST_CASE("the packets counted are the ones the network was given") {
    for (const methods::Method method : {methods::Method::kNaive, methods::Method::kPrediction,
                                         methods::Method::kRollback, methods::Method::kAdaptive}) {
        methods::Session game(net::kTargetConditions, 3, {.method = method});
        play_random(game, 3);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CAPTURE(methods::name(method));
            CAPTURE(player);
            const int to = methods::peer_to_peer(method) ? 1 - player : kServer;
            const int back = methods::peer_to_peer(method) ? 1 - player : kServer;
            CHECK(game.traffic(player, to).packets == game.stats_to_server(player).sent);
            CHECK(game.traffic(back, player).packets == game.stats_to_client(player).sent);
            CHECK(game.stats_to_server(player).lost > 0);
        }
    }
}

TEST_CASE("tracing adds bytes to the packets but not to the count") {
    const methods::Settings settings{.method = methods::Method::kPrediction};
    methods::Session plain(net::kTargetConditions, 5, settings);
    methods::Session traced(net::kTargetConditions, 5, settings);
    traced.trace(1, 100'000);
    play_random(plain, 5);
    play_random(traced, 5);
    CHECK(plain.true_state() == traced.true_state());
    for (int from = 0; from <= kServer; ++from) {
        for (int to = 0; to <= kServer; ++to) {
            CAPTURE(from);
            CAPTURE(to);
            CHECK(plain.traffic(from, to) == traced.traffic(from, to));
        }
    }
}

// With a shorter history, each message carries fewer ticks of keys: the same
// layouts as above, with that many ticks at most, unless a peer sends them
// again.
TEST_CASE("the history sets how many ticks of keys a message carries") {
    for (const int history : {1, 2, 4, 8}) {
        CAPTURE(history);
        methods::Session naive(net::Conditions{}, 1,
                               {.method = methods::Method::kNaive, .input_history_ticks = history});
        methods::Session rollback(net::Conditions{}, 1,
                                  {.method = methods::Method::kRollback, .input_history_ticks = history});
        play(naive, kRight);
        play(rollback, kRight);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CAPTURE(player);
            CHECK(naive.traffic(player, kServer).largest == 10 + 7 * history);
            // A peer also sends again what the other has not acknowledged:
            // on a perfect network with delay 2, the 3 newest ticks. Below
            // that, the rest of them follow (4 bytes, then 3 a tick).
            constexpr int kUnacknowledged = 3;
            CHECK(rollback.traffic(player, 1 - player).largest ==
                  (history >= kUnacknowledged ? 24 + 3 * history : 24 + 4 + 3 * kUnacknowledged));
            // A perfect network: every message arrives, the history is never needed.
            CHECK(naive.server_metrics(player).missing_inputs == 0);
        }
    }
}

// Keys to the server are only sent again by the history: with one tick, a
// lost message is a lost key. With 8, losing 8 messages in a row is needed.
TEST_CASE("with a history of one tick, a lost message loses keys") {
    for (const int history : {1, 8}) {
        CAPTURE(history);
        methods::Session game(net::kTargetConditions, 3,
                              {.method = methods::Method::kNaive, .input_history_ticks = history});
        play_random(game, 3);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CAPTURE(player);
            if (history == 1) {
                CHECK(game.server_metrics(player).missing_inputs > 0);
            } else {
                CHECK(game.server_metrics(player).missing_inputs == 0);
            }
        }
    }
}
