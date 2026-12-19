#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

#include "bots/aimer.hpp"
#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

namespace {

net::Conditions round_trip(int milliseconds) {
    return {.latency = std::chrono::microseconds(milliseconds * 500)};
}

methods::Settings prediction(int buffer_ticks, int interpolation_ticks,
                             methods::BulletView bullets = methods::BulletView::kOwnPredicted) {
    return {.method = methods::Method::kPrediction,
            .buffer_ticks = buffer_ticks,
            .interpolation_ticks = interpolation_ticks,
            .bullets = bullets};
}

// Plays a match between random bots, then holds the last keys until
// everything has arrived.
void play_match(methods::Session& game, std::uint64_t bot_seed) {
    bots::RandomInputs bots(bot_seed);
    sim::Inputs pressed{};
    while (!sim::match_over(game.server_state())) {
        pressed = bots.next();
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

template <typename T>
T median(std::vector<T> values) {
    REQUIRE(!values.empty());
    std::ranges::sort(values);
    return values[values.size() / 2];
}

// A match between bots that walk towards the opponent they see and fire.
void play_aimed_match(methods::Session& game) {
    bots::Aimer bots(2026);
    sim::Inputs pressed{};
    while (!sim::match_over(game.server_state())) {
        pressed = bots.next({&game.screen(0), &game.screen(1)});
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

// Both players together.
std::vector<double> hit_gaps(const methods::Session& game) {
    std::vector<double> gaps = game.metrics(0).hit_gaps;
    const std::vector<double>& more = game.metrics(1).hit_gaps;
    gaps.insert(gaps.end(), more.begin(), more.end());
    return gaps;
}

}  // namespace

TEST_CASE("on a perfect network, prediction is a local game") {
    methods::Session game(net::Conditions{}, 1, prediction(0, 0));
    bots::RandomInputs bots(1);
    sim::State local = sim::initial_state();
    for (int i = 0; i < 600; ++i) {
        const sim::Inputs pressed = bots.next();
        game.tick(pressed);
        local = sim::step(local, pressed);
        REQUIRE(game.screen(0) == local);
        REQUIRE(game.screen(1) == local);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::PlayerMetrics& metrics = game.metrics(player);
        CHECK(metrics.own_delays.size() > 20);
        CHECK(std::ranges::all_of(metrics.own_delays, [](int d) { return d == 0; }));
        CHECK(std::ranges::all_of(metrics.opponent_delays, [](int d) { return d == 0; }));
        CHECK(game.client_metrics(player).corrections.empty());
        CHECK(game.client_metrics(player).opponent_holds == 0);
    }
}

TEST_CASE("own keys show at once; the opponent's after the round trip, buffer and interpolation") {
    for (int buffer = 0; buffer <= 2; ++buffer) {
        for (int interpolation = 0; interpolation <= 3; ++interpolation) {
            CAPTURE(buffer);
            CAPTURE(interpolation);
            methods::Session game(round_trip(150), 1, prediction(buffer, interpolation));
            bots::RandomInputs bots(2);
            for (int i = 0; i < 1200; ++i) {
                game.tick(bots.next());
            }
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                const methods::PlayerMetrics& metrics = game.metrics(player);
                REQUIRE(metrics.own_delays.size() > 40);
                REQUIRE(metrics.opponent_delays.size() > 40);
                CHECK(std::ranges::all_of(metrics.own_delays, [](int d) { return d == 0; }));
                CHECK(std::ranges::all_of(metrics.opponent_delays, [&](int d) {
                    return d == 10 + buffer + interpolation;
                }));
            }
        }
    }
}

TEST_CASE("when the guess about the opponent is right, nothing is corrected") {
    methods::Session game(round_trip(150), 1, prediction(2, 2));
    bots::RandomInputs bots(3);
    // Red keeps the same keys all match long: guessing they go on is right.
    const sim::PlayerInput red{sim::kLeft};
    for (int i = 0; i < 2000; ++i) {
        game.tick({bots.next()[0], red});
    }
    CHECK(game.client_metrics(0).corrections.empty());
    CHECK(game.metrics(0).own_jumps == 0);
}

TEST_CASE("when the opponent changes keys, the guess is wrong and corrected") {
    // Over a match, random bots sometimes fire at each other: a hit or a miss
    // guessed wrong moves the player's own circle.
    methods::Session game(round_trip(150), 1, prediction(2, 2));
    play_match(game, 2026);
    std::size_t corrections = 0;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        corrections += game.client_metrics(player).corrections.size();
    }
    CHECK(corrections > 0);
}

TEST_CASE("at the target conditions, prediction ends on the server's state") {
    methods::Session game(net::kTargetConditions, 5, prediction(2, 2));
    play_match(game, 5);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        CHECK(game.screen(player) == game.server_state());
        CHECK(game.unmeasured_own(player) == 0);
        CHECK(game.unmeasured_opponent(player) == 0);
    }
}

TEST_CASE("at the target conditions, interpolation keeps the opponent from jumping") {
    methods::Session naive(net::kTargetConditions, 1,
                           {.method = methods::Method::kNaive, .buffer_ticks = 2});
    methods::Session predicted(net::kTargetConditions, 1, prediction(2, 2));
    play_match(naive, 2026);
    play_match(predicted, 2026);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        // Lost and late states: the naive screen shows several ticks at once.
        CHECK(naive.metrics(player).opponent_jumps > 10);
        // Prediction fills them in between the states around them.
        CHECK(predicted.metrics(player).opponent_jumps == 0);
        CHECK(predicted.client_metrics(player).opponent_interpolated > 50);
        // The price: the opponent is shown up to 2 ticks later than in naive.
        // The pace is set by the first state received: when it came early,
        // the opponent is shown closer to the newest state, and has to wait
        // for it a little more often.
        const int later = median(predicted.metrics(player).opponent_delays) -
                          median(naive.metrics(player).opponent_delays);
        CHECK(later >= 1);
        CHECK(later <= 2);
        CHECK(predicted.client_metrics(player).opponent_holds < 30);
        CHECK(std::ranges::all_of(predicted.metrics(player).own_delays,
                                  [](int d) { return d == 0; }));
    }
}

TEST_CASE("bullets: in the opponent's time they leave the opponent, in the present they do not") {
    methods::Session own(net::kTargetConditions, 1, prediction(2, 2));
    methods::Session all(net::kTargetConditions, 1,
                         prediction(2, 2, methods::BulletView::kAllPredicted));
    play_match(own, 2026);
    play_match(all, 2026);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CAPTURE(player);
        const std::vector<double>& with_opponent = own.metrics(player).spawn_gaps;
        const std::vector<double>& present = all.metrics(player).spawn_gaps;
        REQUIRE(with_opponent.size() > 20);
        REQUIRE(present.size() > 20);
        // A bullet starts at the centre of its shooter, and moves 8 pixels a
        // tick: at most one tick late or lost before it is first seen.
        CHECK(std::ranges::max(with_opponent) <= 16.0);
        // In the present, it is first seen far ahead of the shooter shown.
        std::vector<double> sorted = present;
        std::ranges::sort(sorted);
        CHECK(sorted[sorted.size() / 2] > 40.0);
    }
}

TEST_CASE("bullets: in the opponent's time, a player is hit by a bullet far away on their screen") {
    methods::Session naive(net::kTargetConditions, 1,
                           {.method = methods::Method::kNaive, .buffer_ticks = 2});
    methods::Session own(net::kTargetConditions, 1, prediction(2, 2));
    methods::Session all(net::kTargetConditions, 1,
                         prediction(2, 2, methods::BulletView::kAllPredicted));
    play_aimed_match(naive);
    play_aimed_match(own);
    play_aimed_match(all);
    REQUIRE(hit_gaps(naive).size() > 20);
    REQUIRE(hit_gaps(own).size() > 20);
    REQUIRE(hit_gaps(all).size() > 20);
    // Touching: player radius 16 plus bullet radius 5, plus the 8 pixels the
    // bullet moves in the tick of the hit.
    CHECK(median(hit_gaps(naive)) <= 29.0);
    CHECK(median(hit_gaps(all)) <= 29.0);
    // The bullet shown is where it was about one round trip ago.
    CHECK(median(hit_gaps(own)) > 80.0);
}

TEST_CASE("with the default settings, the opponent never jumps at the target conditions") {
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        CAPTURE(seed);
        methods::Session random(net::kTargetConditions, seed, methods::Settings{});
        methods::Session aimed(net::kTargetConditions, seed, methods::Settings{});
        play_match(random, 2026);
        play_aimed_match(aimed);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CAPTURE(player);
            CHECK(random.metrics(player).opponent_jumps == 0);
            CHECK(aimed.metrics(player).opponent_jumps == 0);
        }
    }
}

namespace {

// An aim from one point towards another, scaled so that its longer axis is
// sim::kMaxAim. Off by at most half a step of 1/127, under 2 px at 480 px.
sim::PlayerInput fire_towards(sim::Vec2 from, sim::Vec2 to) {
    const std::int64_t dx = to.x - from.x;
    const std::int64_t dy = to.y - from.y;
    const std::int64_t longest = std::max({std::abs(dx), std::abs(dy), std::int64_t{1}});
    const auto scale = [longest](std::int64_t v) {
        return static_cast<std::int8_t>((v * sim::kMaxAim + (v >= 0 ? longest : -longest) / 2) / longest);
    };
    return {.buttons = sim::kFire, .aim_x = scale(dx), .aim_y = scale(dy)};
}

methods::Settings hitscan_prediction(int buffer_ticks, int interpolation_ticks) {
    methods::Settings settings = prediction(buffer_ticks, interpolation_ticks);
    settings.rules = {.weapon = sim::Weapon::kHitscan, .arena = sim::Arena::kWalls};
    return settings;
}

}  // namespace

TEST_CASE("on a perfect network, the instant shot seen is the server's") {
    methods::Session game(net::Conditions{}, 1, hitscan_prediction(0, 0));
    bots::RandomInputs bots(5);
    sim::State local = sim::initial_state(game.settings().rules);
    int hits = 0;
    for (int i = 0; i < 3000; ++i) {
        sim::Inputs pressed = bots.next();
        if (i % 7 == 0) {  // Aim at the opponent now and then.
            const auto& players = game.screen(0).players;
            pressed[0] = fire_towards(players[0].position, players[1].position);
        }
        game.tick(pressed);
        local = sim::step(local, pressed);
        REQUIRE(game.screen(0) == local);
        REQUIRE(game.screen(1) == local);
        hits += local.shots[0].hit ? 1 : 0;
    }
    CHECK(hits > 5);
    CHECK(game.client_metrics(0).corrections.empty());
}

TEST_CASE("with latency, a hit on the opponent shown in the past is refused, then corrected") {
    // Red walks up; Blue walks down, then aims at Red as Blue's screen shows
    // them, 100 ms and more in the past. Blue's screen shows a hit, and Blue
    // back at the start of a new round; the server, which judges against the
    // present, sees a miss, and Blue's circle jumps back where it was.
    methods::Settings settings = hitscan_prediction(2, 3);
    settings.rules.arena = sim::Arena::kOpen;
    methods::Session game(round_trip(200), 1, settings);
    bool seen_hit = false;
    bool server_judged = false;
    bool server_hit = false;
    // Ticks counted from the end of the round start freeze.
    constexpr int kFrozen = sim::kFreezeTicks;
    for (int tick = 1 - kFrozen; tick <= 120; ++tick) {  // Long after the verdict reached Blue.
        const std::uint8_t blue = tick < 30 ? sim::kDown : 0;
        sim::Inputs pressed{sim::PlayerInput{blue}, sim::PlayerInput{sim::kUp}};
        if (tick == 40) {
            const auto& shown = game.screen(0).players;
            pressed[0] = fire_towards(shown[0].position, shown[1].position);
        }
        game.tick(pressed);
        if (tick == 40) {
            seen_hit = game.screen(0).shots[0].hit;
        }
        if (!server_judged && game.server_state().shots[0].fired) {
            server_judged = true;
            server_hit = game.server_state().shots[0].hit;
        }
    }
    CHECK(seen_hit);
    REQUIRE(server_judged);
    CHECK_FALSE(server_hit);
    CHECK(game.server_state().players[0].score == 0);
    const auto& corrections = game.client_metrics(0).corrections;
    CHECK(std::ranges::any_of(corrections, [](double px) { return px > 100.0; }));
}
