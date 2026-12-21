#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/server.hpp"
#include "methods/session.hpp"

using namespace std::chrono_literals;

namespace {

constexpr std::array<std::uint8_t, 4> kMoves{sim::kUp, sim::kRight, sim::kDown, sim::kLeft};

// Player 0's keys: each move held `hold` ticks, then the next one. Element
// t - 1 is the key of client tick t.
std::vector<sim::PlayerInput> held_keys(int count, int hold) {
    std::vector<sim::PlayerInput> keys;
    for (int t = 0; t < count; ++t) {
        keys.push_back({kMoves[static_cast<std::size_t>(t / hold) % kMoves.size()]});
    }
    return keys;
}

struct Fed {
    // The client tick the server had played, after each of its ticks.
    std::vector<std::uint32_t> played;
    methods::ServerMetrics metrics;
};

// Player 0 sends key t at server tick t, with the keys of the `history`
// ticks before; it arrives at the tick `arrival(t)` returns (no arrival:
// lost). Claims are set on the client ticks listed. The server plays until
// it has played the last key, or could have.
Fed feed(methods::Pace pace, const std::vector<sim::PlayerInput>& keys,
         const std::function<std::optional<int>(int)>& arrival, int history = 8,
         const std::vector<int>& claimed = {}) {
    methods::Server server(2, {}, methods::HitRule::kPresent, 0, {}, 0, pace);
    const int count = static_cast<int>(keys.size());
    std::vector<std::vector<int>> arriving(static_cast<std::size_t>(count + 64));
    for (int t = 1; t <= count; ++t) {
        if (const std::optional<int> at = arrival(t)) {
            arriving[static_cast<std::size_t>(*at)].push_back(t);
        }
    }
    Fed fed;
    for (int now = 1; now < static_cast<int>(arriving.size()) &&
                      (fed.played.empty() || fed.played.back() < static_cast<std::uint32_t>(count));
         ++now) {
        for (const int t : arriving[static_cast<std::size_t>(now)]) {
            protocol::InputMessage message{.tick = static_cast<std::uint32_t>(t),
                                           .count = static_cast<std::uint8_t>(std::min(history, t))};
            for (int i = 0; i < message.count; ++i) {
                message.inputs[i] = keys[static_cast<std::size_t>(t - 1 - i)];
                message.claims[i].hit =
                    std::ranges::find(claimed, t - i) != claimed.end();
            }
            server.receive(0, message);
        }
        fed.played.push_back(server.tick().input_ticks[0]);
    }
    fed.metrics = server.metrics(0);
    return fed;
}

// Whether client tick t was played.
bool played(const Fed& fed, std::uint32_t t) {
    return std::ranges::find(fed.played, t) != fed.played.end();
}

// The ticks played never go back, and every key that differs from the one
// before it (a press or a release) is played.
void check_order_and_changes(const Fed& fed, const std::vector<sim::PlayerInput>& keys) {
    CHECK(std::ranges::is_sorted(fed.played));
    const std::uint32_t last = fed.played.back();
    for (std::uint32_t t = 2; t <= last; ++t) {
        if (keys[t - 1] != keys[t - 2]) {
            CAPTURE(t);
            CHECK(played(fed, t));
        }
    }
}

// Server ticks between the last key's sending and its playing.
int final_lag(const Fed& fed) {
    return static_cast<int>(fed.played.size()) - static_cast<int>(fed.played.back());
}

}  // namespace

TEST_CASE("keys that arrive later wait instead of being replaced") {
    const std::vector<sim::PlayerInput> keys = held_keys(300, 5);
    // Each key arrives when sent, then 5 ticks later from key 100 on.
    const auto later = [](int t) { return std::optional<int>(t < 100 ? t : t + 5); };
    const Fed once = feed(methods::Pace::kOnce, keys, later);
    // Every key from 100 on arrives after its turn.
    CHECK(once.metrics.missing_inputs == 201);
    CHECK(once.metrics.pace_holds == 0);

    const Fed follow = feed(methods::Pace::kFollow, keys, later);
    CHECK(follow.metrics.missing_inputs == 0);
    // Played 2 ticks after sending, then 5: three waits.
    CHECK(follow.metrics.pace_holds == 3);
    CHECK(follow.metrics.pace_skips == 0);
    check_order_and_changes(follow, keys);
    for (std::uint32_t t = 1; t <= 300; ++t) {
        CAPTURE(t);
        CHECK(played(follow, t));
    }
}

TEST_CASE("keys that arrive sooner skip only repeated keys, slowly") {
    const std::vector<sim::PlayerInput> keys = held_keys(700, 5);
    // 6 ticks on the way, then none from key 100 on.
    const auto sooner = [](int t) { return std::optional<int>(t < 100 ? t + 6 : t); };
    const Fed once = feed(methods::Pace::kOnce, keys, sooner);
    CHECK(final_lag(once) == 8);

    const Fed follow = feed(methods::Pace::kFollow, keys, sooner);
    CHECK(follow.metrics.missing_inputs == 0);
    CHECK(follow.metrics.pace_holds == 0);
    // Back to 2 ticks after sending, as if the keys had always come at once.
    CHECK(follow.metrics.pace_skips == 6);
    CHECK(final_lag(follow) == 2);
    check_order_and_changes(follow, keys);
    // Each skipped key repeats the one before it.
    for (std::uint32_t t = 2; t <= 700; ++t) {
        if (!played(follow, t)) {
            CAPTURE(t);
            CHECK(keys[t - 1] == keys[t - 2]);
        }
    }
    // Two looks see the keys ahead before each skip; the skip itself waits
    // for a repeated key, so two skips are at least one look apart.
    std::vector<std::size_t> skipped_at;
    for (std::size_t i = 1; i < follow.played.size(); ++i) {
        if (follow.played[i] == follow.played[i - 1] + 2) {
            skipped_at.push_back(i);
        }
    }
    REQUIRE(skipped_at.size() == 6);
    for (std::size_t i = 1; i < skipped_at.size(); ++i) {
        CHECK(skipped_at[i] - skipped_at[i - 1] >= methods::Server::kPaceCheckTicks);
    }
}

TEST_CASE("a key with a claim is never skipped") {
    const std::vector<sim::PlayerInput> keys = held_keys(700, 700);  // One key held.
    const auto sooner = [](int t) { return std::optional<int>(t < 100 ? t + 6 : t); };
    std::vector<int> claimed;
    for (int t = 100; t <= 700; ++t) {
        claimed.push_back(t);
    }
    // Every key repeats, but each from 100 on claims a hit: none is skipped.
    const Fed follow = feed(methods::Pace::kFollow, keys, sooner, 8, claimed);
    CHECK(follow.metrics.pace_skips == 0);
    CHECK(feed(methods::Pace::kFollow, keys, sooner).metrics.pace_skips == 6);
}

TEST_CASE("a key lost while later ones arrived is replaced, not waited for") {
    const std::vector<sim::PlayerInput> keys = held_keys(300, 5);
    // One key a message: key 50 is lost for good, key 51 comes in time.
    const auto lose_50 = [](int t) { return t == 50 ? std::nullopt : std::optional<int>(t); };
    const Fed follow = feed(methods::Pace::kFollow, keys, lose_50, 1);
    CHECK(follow.metrics.missing_inputs == 1);
    CHECK(follow.metrics.pace_holds == 0);
    CHECK(feed(methods::Pace::kOnce, keys, lose_50, 1).metrics.missing_inputs == 1);
}

TEST_CASE("a stall makes the queue wait at most kMaxHoldRun ticks in a row") {
    const std::vector<sim::PlayerInput> keys = held_keys(300, 5);
    // The keys sent from 100 to 129 all arrive at 130.
    const auto stall = [](int t) { return std::optional<int>(t >= 100 && t < 130 ? 130 : t); };
    const Fed follow = feed(methods::Pace::kFollow, keys, stall);
    CHECK(follow.metrics.pace_holds == methods::Server::kMaxHoldRun);
    CHECK(follow.metrics.missing_inputs > 0);
    CHECK(std::ranges::is_sorted(follow.played));
}

namespace {

// A perfect network whose round trip goes from `from` to `to` at 20 s.
net::Conditions route_change(std::chrono::milliseconds from, std::chrono::milliseconds to) {
    net::Conditions conditions;
    conditions.latency = from / 2;
    conditions.change_at = 20s;
    conditions.changed_latency = to / 2;
    return conditions;
}

methods::Settings prediction(methods::Pace pace) {
    methods::Settings settings;
    settings.method = methods::Method::kPrediction;
    settings.pace = pace;
    return settings;
}

void play_match(methods::Session& game) {
    bots::RandomInputs bots(7);
    sim::Inputs pressed{};
    while (!sim::match_over(game.server_state())) {
        pressed = bots.next();
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

}  // namespace

TEST_CASE("prediction keeps playing its keys when the round trip grows") {
    methods::Session once(route_change(50ms, 200ms), 1, prediction(methods::Pace::kOnce));
    play_match(once);
    methods::Session follow(route_change(50ms, 200ms), 1, prediction(methods::Pace::kFollow));
    play_match(follow);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        // Every key of the last 40 s is too late.
        CHECK(once.server_metrics(player).missing_inputs > 2'000);
        const methods::ServerMetrics& metrics = follow.server_metrics(player);
        CHECK(metrics.missing_inputs == 0);
        // 75 ms more on the way to the server, 4.5 ticks, of which the
        // buffer's 2 ticks take part: a few waits, once.
        CHECK(metrics.pace_holds >= 2);
        CHECK(metrics.pace_holds <= 3);
        CHECK(metrics.pace_skips == 0);
        CHECK(follow.screen(player) == follow.server_state());
    }
    // The same again.
    methods::Session again(route_change(50ms, 200ms), 1, prediction(methods::Pace::kFollow));
    play_match(again);
    CHECK(again.server_state() == follow.server_state());
    CHECK(sim::hash_state(again.server_state()) == sim::hash_state(follow.server_state()));
}

TEST_CASE("prediction's server comes back when the round trip drops") {
    methods::Session follow(route_change(200ms, 50ms), 1, prediction(methods::Pace::kFollow));
    play_match(follow);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        const methods::ServerMetrics& metrics = follow.server_metrics(player);
        CHECK(metrics.missing_inputs == 0);
        CHECK(metrics.pace_holds == 0);
        // 75 ms less: the queue skips back 4 or 5 ticks, one at a time.
        CHECK(metrics.pace_skips >= 4);
        CHECK(metrics.pace_skips <= 5);
        CHECK(follow.screen(player) == follow.server_state());
    }
}
