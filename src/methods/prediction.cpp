#include "methods/prediction.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace methods {

namespace {

double distance_in_pixels(sim::Vec2 a, sim::Vec2 b) {
    const double dx = static_cast<double>(a.x) - static_cast<double>(b.x);
    const double dy = static_cast<double>(a.y) - static_cast<double>(b.y);
    return std::sqrt(dx * dx + dy * dy) / sim::kUnitsPerPixel;
}

// The point a fraction num / den of the way from a to b. Integers only, so
// that every machine shows the same thing.
sim::Vec2 between(sim::Vec2 a, sim::Vec2 b, std::int64_t num, std::int64_t den) {
    const auto mix = [&](std::int32_t from, std::int32_t to) {
        return static_cast<std::int32_t>(from + (std::int64_t{to} - from) * num / den);
    };
    return {mix(a.x, b.x), mix(a.y, b.y)};
}

// The state at a tick between two received ones, a.tick < tick < b.tick.
protocol::StateMessage interpolate(const protocol::StateMessage& a,
                                   const protocol::StateMessage& b, std::uint32_t tick) {
    protocol::StateMessage result = a;  // Everything not moved comes from the older one.
    result.state.tick = tick;
    if (rounds_played(a.state) != rounds_played(b.state)) {
        return result;  // A round started in between: do not slide across the arena.
    }
    const std::int64_t num = tick - a.state.tick;
    const std::int64_t den = b.state.tick - a.state.tick;
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        result.state.players[i].position =
            between(a.state.players[i].position, b.state.players[i].position, num, den);
        for (int slot = 0; slot < sim::kMaxBulletsPerPlayer; ++slot) {
            const sim::Bullet& from = a.state.bullets[i][slot];
            const sim::Bullet& to = b.state.bullets[i][slot];
            // The same bullet in both: the slot did not change hands.
            if (from.active && to.active && from.velocity == to.velocity) {
                result.state.bullets[i][slot].position =
                    between(from.position, to.position, num, den);
            }
        }
    }
    return result;
}

}  // namespace

PredictionClient::PredictionClient(int player, const Settings& settings)
    : player_(player),
      opponent_(1 - player),
      settings_(settings),
      predicted_(sim::initial_state(settings.rules)) {
    screen_.state = predicted_;
}

void PredictionClient::update(std::uint32_t tick, sim::PlayerInput pressed,
                              std::span<const protocol::StateMessage> received) {
    const sim::Vec2 seen = screen_.state.players[opponent_].position;
    const std::uint16_t seen_round = screen_.state.round;
    unconfirmed_.push_back({tick, pressed, seen, seen_round});
    if (opponent_tick_ >= 0) {
        ++opponent_tick_;
    }

    // What the screen would show without news from the server.
    sim::State expected = predicted_;
    if (!sim::match_over(expected)) {
        expected = sim::step(expected, inputs_with(own_shot(pressed, seen_round, expected)),
                             aimed_at(seen));
    }

    const bool newer = store(received);
    if (settings_.pace == Pace::kFollow) {
        follow_states(newer);
    }
    if (newer) {
        reconcile();
        const sim::Vec2 before = expected.players[player_].position;
        const sim::Vec2 after = predicted_.players[player_].position;
        if (before != after) {
            metrics_.corrections.push_back(distance_in_pixels(before, after));
        }
    } else {
        predicted_ = expected;
    }
    compose(tick, pressed);
}

bool PredictionClient::store(std::span<const protocol::StateMessage> received) {
    bool newer = false;
    for (const protocol::StateMessage& message : received) {
        if (states_.empty() || message.state.tick > states_.rbegin()->first) {
            newer = true;
        }
        states_.try_emplace(message.state.tick, message);
    }
    while (states_.size() > kKeptStates) {
        states_.erase(states_.begin());
    }
    if (newer && opponent_tick_ < 0) {
        opponent_tick_ =
            std::int64_t{states_.rbegin()->first} - settings_.interpolation_ticks;
    }
    return newer;
}

void PredictionClient::follow_states(bool newer) {
    if (states_.empty() || sim::match_over(states_.rbegin()->second.state)) {
        return;  // After the end no newer state will ever come: nothing is late.
    }
    const std::int64_t newest = states_.rbegin()->first;
    if (newer) {
        lead_ = std::min(lead_, newest - opponent_tick_);
        hold_run_ = 0;
    }
    if (++ticks_since_look_ >= kPaceCheckTicks) {
        ticks_since_look_ = 0;
        const bool ahead = lead_ != kNoLead && lead_ > settings_.interpolation_ticks;
        ahead_looks_ = ahead && !step_wanted_ ? ahead_looks_ + 1 : 0;
        if (ahead_looks_ >= 2) {
            step_wanted_ = true;
            ahead_looks_ = 0;
        }
        lead_ = kNoLead;
    }

    if (opponent_tick_ > newest) {
        if (hold_run_ < kMaxHoldRun) {
            --opponent_tick_;
            ++hold_run_;
            ++metrics_.pace_holds;
        }
        step_wanted_ = false;  // The states are no longer ahead.
    } else if (step_wanted_ && opponent_tick_ < newest) {
        const auto skipped = states_.find(static_cast<std::uint32_t>(opponent_tick_));
        if (skipped != states_.end() && !skipped->second.state.shots[opponent_].fired) {
            ++opponent_tick_;
            ++metrics_.pace_steps;
            step_wanted_ = false;
        }
    }
}

// Starts again from the newest state, and plays the keys the server has not
// played yet on top of it. The opponent is assumed to keep their keys.
void PredictionClient::reconcile() {
    const protocol::StateMessage& newest = states_.rbegin()->second;
    const std::uint32_t played = newest.input_ticks[player_];
    while (!unconfirmed_.empty() && unconfirmed_.front().tick <= played) {
        unconfirmed_.pop_front();
    }
    opponent_guess_ = newest.inputs[opponent_];
    predicted_ = newest.state;
    for (const Unconfirmed& keys : unconfirmed_) {
        if (sim::match_over(predicted_)) {
            break;
        }
        predicted_ = sim::step(predicted_,
                               inputs_with(own_shot(keys.input, keys.seen_round, predicted_)),
                               aimed_at(keys.seen));
    }
}

sim::Inputs PredictionClient::inputs_with(sim::PlayerInput own) const {
    sim::Inputs inputs;
    inputs[player_] = own;
    inputs[opponent_] = opponent_guess_;
    if (settings_.rules.weapon == sim::Weapon::kHitscan) {
        // An instant shot cannot be seen coming: only the server's word counts.
        inputs[opponent_].buttons &= static_cast<std::uint8_t>(~sim::kFire);
    }
    return inputs;
}

// A shot pressed at an opponent shown in another round than the player's own
// circle is not played on this screen: it aims at a ghost. The server judges it.
sim::PlayerInput PredictionClient::own_shot(sim::PlayerInput pressed, std::uint16_t seen_round,
                                            const sim::State& state) const {
    if (seen_round != state.round) {
        pressed.buttons &= static_cast<std::uint8_t>(~sim::kFire);
    }
    return pressed;
}

// The shot update() is about to play on this screen, played ahead of time.
protocol::Claim PredictionClient::claim(sim::PlayerInput pressed) const {
    if (sim::match_over(predicted_)) {
        return {};
    }
    const sim::Vec2 seen = screen_.state.players[opponent_].position;
    const sim::State next = sim::step(
        predicted_, inputs_with(own_shot(pressed, screen_.state.round, predicted_)), aimed_at(seen));
    const sim::Shot& shot = next.shots[player_];
    if (!shot.fired || !shot.hit) {
        return {};
    }
    return {.hit = true, .target = seen};
}

sim::HitContext PredictionClient::aimed_at(sim::Vec2 seen) const {
    sim::HitContext context;
    context.target[player_] = seen;
    return context;
}

// The state the opponent is shown from: the one of opponent_tick_ if it has
// arrived, between its neighbours if it was lost or overtaken, or the newest
// if it has not arrived yet.
protocol::StateMessage PredictionClient::opponent_view() {
    if (states_.empty() || opponent_tick_ < 1) {
        return {.state = sim::initial_state(settings_.rules)};
    }
    const std::uint32_t newest = states_.rbegin()->first;
    std::uint32_t target = static_cast<std::uint32_t>(opponent_tick_);
    if (target > newest) {
        target = newest;
        // After the end, no newer state will ever come: nothing is late.
        if (!sim::match_over(states_.rbegin()->second.state)) {
            ++metrics_.opponent_holds;
        }
    }
    const auto after = states_.lower_bound(target);
    if (after->first == target || after == states_.begin()) {
        return after->second;
    }
    ++metrics_.opponent_interpolated;
    return interpolate(std::prev(after)->second, after->second, target);
}

void PredictionClient::compose(std::uint32_t tick, sim::PlayerInput pressed) {
    const protocol::StateMessage past = opponent_view();

    Screen screen{.state = past.state, .opponent_tick = past.state.tick};
    screen.rounds[player_] = rounds_played(predicted_);
    screen.rounds[opponent_] = rounds_played(past.state);
    sim::State& shown = screen.state;
    shown.tick = predicted_.tick;
    shown.players[player_] = predicted_.players[player_];
    shown.bullets[player_] = predicted_.bullets[player_];
    shown.shots[player_] = predicted_.shots[player_];  // The opponent's: from the past.
    if (settings_.bullets == BulletView::kAllPredicted) {
        shown.bullets[opponent_] = predicted_.bullets[opponent_];
    }
    // The score is the server's: neither in the past nor guessed.
    if (!states_.empty()) {
        const sim::State& newest = states_.rbegin()->second.state;
        for (int i = 0; i < sim::kPlayerCount; ++i) {
            shown.players[i].score = newest.players[i].score;
        }
    }
    screen.input_ticks[player_] = tick;
    screen.inputs[player_] = pressed;
    screen.input_ticks[opponent_] = past.input_ticks[opponent_];
    screen.inputs[opponent_] = past.inputs[opponent_];
    screen.times_hit = predicted_.players[opponent_].score;
    screen.own_round = predicted_.round;
    screen_ = screen;
}

}  // namespace methods
