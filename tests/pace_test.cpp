#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "bots/random_inputs.hpp"
#include "methods/prediction.hpp"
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

TEST_CASE("the queue catches up with keys that all come much later") {
    const std::vector<sim::PlayerInput> keys = held_keys(400, 5);
    // More than the buffer and one run of waits can take.
    const auto later = [](int t) { return std::optional<int>(t < 100 ? t : t + 27); };
    CHECK(feed(methods::Pace::kOnce, keys, later).metrics.missing_inputs == 301);

    const Fed follow = feed(methods::Pace::kFollow, keys, later);
    // While nothing comes, 27 ticks: the buffer's 2, 8 waits, 17 keys
    // replaced. Then 17 more waits while the late keys come, and none missing.
    CHECK(follow.metrics.pace_holds == 25);
    CHECK(follow.metrics.missing_inputs == 17);
    CHECK(final_lag(follow) == 27);
    CHECK(std::ranges::is_sorted(follow.played));
    for (std::uint32_t t = 120; t <= 400; ++t) {
        CAPTURE(t);
        CHECK(played(follow, t));
    }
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

// Prediction's client: the tick it shows the opponent at.

namespace {

struct Shown {
    std::vector<std::uint32_t> ticks;  // The opponent's tick on screen, by client tick.
    methods::ClientMetrics metrics;
};

// The server sends state n at tick n; it arrives at the tick `arrival(n)`
// returns (no arrival: lost). In the states `fired` says, the opponent fires.
Shown show(methods::Pace pace, int count, const std::function<std::optional<int>(int)>& arrival,
           const std::function<bool(int)>& fired = [](int) { return false; }) {
    methods::Settings settings;
    settings.pace = pace;
    methods::PredictionClient client(0, settings);
    std::vector<std::vector<protocol::StateMessage>> arriving(static_cast<std::size_t>(count + 1));
    for (int n = 1; n <= count; ++n) {
        const std::optional<int> at = arrival(n);
        if (at && *at <= count) {
            protocol::StateMessage message{.state = sim::initial_state()};
            message.state.tick = static_cast<std::uint32_t>(n);
            message.state.shots[1].fired = fired(n);
            arriving[static_cast<std::size_t>(*at)].push_back(message);
        }
    }
    Shown shown;
    for (int now = 1; now <= count; ++now) {
        client.update(static_cast<std::uint32_t>(now), {},
                      arriving[static_cast<std::size_t>(now)]);
        shown.ticks.push_back(client.screen().opponent_tick);
    }
    shown.metrics = client.metrics();
    return shown;
}

// Ticks between the newest state sent and the one shown, at the end.
int final_age(const Shown& shown) {
    return static_cast<int>(shown.ticks.size()) - static_cast<int>(shown.ticks.back());
}

// The mean delay of the last key changes of `player` seen by the opponent.
double last_opponent_delay(const methods::Session& game, int player) {
    const std::vector<int>& delays = game.metrics(player).opponent_delays;
    constexpr std::size_t kLast = 50;
    REQUIRE(delays.size() > kLast);
    double sum = 0;
    for (std::size_t i = delays.size() - kLast; i < delays.size(); ++i) {
        sum += delays[i];
    }
    return sum / kLast;
}

}  // namespace

TEST_CASE("the opponent waits when states arrive later, and is then shown on time") {
    const auto later = [](int n) { return std::optional<int>(n < 100 ? n : n + 5); };
    const Shown once = show(methods::Pace::kOnce, 400, later);
    // From then on, no state is ever here when it is to be shown.
    CHECK(once.metrics.opponent_holds > 290);
    CHECK(once.metrics.pace_holds == 0);

    const Shown follow = show(methods::Pace::kFollow, 400, later);
    // 5 ticks later, of which interpolation takes 3: two waits.
    CHECK(follow.metrics.pace_holds == 2);
    CHECK(follow.metrics.opponent_holds == 0);
    CHECK(follow.metrics.pace_steps == 0);
    CHECK(std::ranges::is_sorted(follow.ticks));
    CHECK(final_age(follow) == 5);
}

TEST_CASE("the opponent comes closer to the present when states arrive sooner, slowly") {
    const auto sooner = [](int n) { return std::optional<int>(n < 100 ? n + 6 : n); };
    CHECK(final_age(show(methods::Pace::kOnce, 700, sooner)) == 9);

    const Shown follow = show(methods::Pace::kFollow, 700, sooner);
    CHECK(follow.metrics.pace_steps == 6);
    CHECK(follow.metrics.pace_holds == 0);
    CHECK(final_age(follow) == 3);
    // One tick stepped over at a time, at least one look apart.
    std::vector<std::size_t> stepped_at;
    for (std::size_t i = 7; i < follow.ticks.size(); ++i) {
        const std::uint32_t step = follow.ticks[i] - follow.ticks[i - 1];
        if (step == 2) {
            stepped_at.push_back(i);
        } else if (follow.ticks[i - 1] > 0) {
            CHECK(step == 1);
        }
    }
    REQUIRE(stepped_at.size() == 6);
    for (std::size_t i = 1; i < stepped_at.size(); ++i) {
        CHECK(stepped_at[i] - stepped_at[i - 1] >= methods::PredictionClient::kPaceCheckTicks);
    }
}

TEST_CASE("a tick where the opponent fires is never stepped over") {
    const auto sooner = [](int n) { return std::optional<int>(n < 100 ? n + 6 : n); };
    CHECK(show(methods::Pace::kFollow, 700, sooner, [](int) { return true; }).metrics.pace_steps ==
          0);
    // Fires on all ticks but one in 7: each step waits for one of those.
    const auto most = [](int n) { return n % 7 != 0; };
    const Shown follow = show(methods::Pace::kFollow, 700, sooner, most);
    CHECK(follow.metrics.pace_steps == 6);
    for (std::size_t i = 1; i < follow.ticks.size(); ++i) {
        if (follow.ticks[i - 1] > 0 && follow.ticks[i] == follow.ticks[i - 1] + 2) {
            CHECK((follow.ticks[i] - 1) % 7 == 0);
        }
    }
}

TEST_CASE("a lost state is filled in, not waited for") {
    const auto lose_50 = [](int n) { return n == 50 ? std::nullopt : std::optional<int>(n); };
    const Shown follow = show(methods::Pace::kFollow, 200, lose_50);
    CHECK(follow.metrics.pace_holds == 0);
    CHECK(follow.metrics.opponent_interpolated == 1);
}

TEST_CASE("a stall moves the opponent back at most kMaxHoldRun ticks") {
    const auto stall = [](int n) { return std::optional<int>(n >= 100 && n < 130 ? 130 : n); };
    const Shown follow = show(methods::Pace::kFollow, 135, stall);
    CHECK(follow.metrics.pace_holds == methods::PredictionClient::kMaxHoldRun);
    CHECK(std::ranges::is_sorted(follow.ticks));
    CHECK(final_age(follow) == 3 + methods::PredictionClient::kMaxHoldRun);
}

TEST_CASE("the opponent catches up with states that all come much later") {
    // More than interpolation and one run of waits can take.
    const auto later = [](int n) { return std::optional<int>(n < 100 ? n : n + 20); };
    const Shown follow = show(methods::Pace::kFollow, 400, later);
    CHECK(follow.metrics.pace_holds == 17);
    CHECK(follow.metrics.opponent_holds < 20);
    CHECK(final_age(follow) == 20);
}

TEST_CASE("prediction shows the opponent as late as the new round trip asks") {
    const auto play = [](std::chrono::milliseconds from, std::chrono::milliseconds to,
                         methods::Pace pace) {
        auto game =
            std::make_unique<methods::Session>(route_change(from, to), 1, prediction(pace));
        play_match(*game);
        return game;
    };
    const auto at_50 = play(50ms, 50ms, methods::Pace::kFollow);
    const auto at_200 = play(200ms, 200ms, methods::Pace::kFollow);
    const auto stuck = play(200ms, 50ms, methods::Pace::kOnce);
    const auto down = play(200ms, 50ms, methods::Pace::kFollow);
    const auto up = play(50ms, 200ms, methods::Pace::kFollow);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        CHECK(last_opponent_delay(*stuck, player) >= last_opponent_delay(*at_50, player) + 8);
        CHECK(last_opponent_delay(*down, player) <= last_opponent_delay(*at_50, player) + 1);
        CHECK(last_opponent_delay(*up, player) <= last_opponent_delay(*at_200, player) + 1);
        CHECK(down->client_metrics(player).pace_steps >= 4);
        CHECK(down->client_metrics(player).pace_steps <= 5);
        CHECK(down->client_metrics(player).pace_holds == 0);
        // The states come 4.5 ticks later, of which interpolation takes 3.
        CHECK(up->client_metrics(player).pace_holds >= 1);
        CHECK(up->client_metrics(player).pace_holds <= 2);
        CHECK(up->client_metrics(player).opponent_holds == 0);
        CHECK(up->metrics(player).opponent_jumps == 0);
        CHECK(down->metrics(player).opponent_jumps == 0);
        // Nothing moves on a network that does not change.
        CHECK(at_50->client_metrics(player).pace_holds == 0);
        CHECK(at_50->client_metrics(player).pace_steps == 0);
        CHECK(stuck->client_metrics(player).pace_steps == 0);
        CHECK(up->screen(player) == up->server_state());
        CHECK(down->screen(player) == down->server_state());
    }
}
