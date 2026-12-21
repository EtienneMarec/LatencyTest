#pragma once

#include <cstdint>
#include <deque>
#include <map>

#include "methods/client.hpp"
#include "methods/settings.hpp"

namespace methods {

// Client-side prediction, reconciliation and interpolation.
//
// - Prediction: the player's own keys are played at once, on a copy of the
//   game, without waiting for the server.
// - Reconciliation: when a state arrives, the copy starts again from it, and
//   the keys the server has not played yet are played again on top.
// - Interpolation: the opponent is shown a few ticks in the past, from the
//   states received, so that their movement stays smooth when a state is late
//   or lost.
//
// With the instant shot, the player's own shots are played against the
// opponent where this screen showed them when the key was pressed: the hit the
// screen shows is the hit the player saw. If the server judges otherwise, the
// next reconciliation corrects it. The opponent's shots are not guessed: they
// come from the server.
//
// Under Pace::kOnce the first state received sets, for the whole match, the
// tick the opponent is shown at. Under Pace::kFollow that tick follows the
// states, one tick at a time, as the server follows the keys (see Server):
// - later, at once: when the state to show has not arrived and no later one
//   has either, the same tick is shown once more, and every later one a tick
//   later. At most kMaxHoldRun times in a row without a newer state, so that
//   a stall does not leave the opponent far in the past.
// - sooner, slowly: when every newest state of kPaceCheckTicks has arrived
//   more than interpolation_ticks ahead of the tick shown, two checks in a
//   row, one tick is stepped over: the first whose state is here and in which
//   the opponent did not fire, so that no shot goes unseen.
class PredictionClient final : public Client {
public:
    PredictionClient(int player, const Settings& settings);

    void update(std::uint32_t tick, sim::PlayerInput pressed,
                std::span<const protocol::StateMessage> received) override;

    [[nodiscard]] protocol::Claim claim(sim::PlayerInput pressed) const override;
    [[nodiscard]] const Screen& screen() const override { return screen_; }
    [[nodiscard]] const ClientMetrics& metrics() const override { return metrics_; }

    // The game as this client believes it is at the tick the server will
    // play its newest keys.
    [[nodiscard]] const sim::State& predicted() const { return predicted_; }

    // Under Pace::kFollow: ticks between two looks at how early states arrive,
    // and the most ticks in a row the opponent waits without a newer state.
    static constexpr int kPaceCheckTicks = 30;
    static constexpr int kMaxHoldRun = 8;

private:
    // States older than this are forgotten: the opponent is never shown that
    // far in the past.
    static constexpr std::uint32_t kKeptStates = 64;

    struct Unconfirmed {
        std::uint32_t tick;
        sim::PlayerInput input;
        sim::Vec2 seen;  // The opponent's position on screen when pressed.
        std::uint16_t seen_round;  // The round that position belongs to.
    };

    // Returns true if a newer state than any before arrived.
    bool store(std::span<const protocol::StateMessage> received);
    // Under Pace::kFollow: moves opponent_tick_ if it has to be.
    void follow_states(bool newer);
    void reconcile();
    [[nodiscard]] sim::Inputs inputs_with(sim::PlayerInput own) const;
    [[nodiscard]] sim::PlayerInput own_shot(sim::PlayerInput pressed, std::uint16_t seen_round,
                                            const sim::State& state) const;
    [[nodiscard]] sim::HitContext aimed_at(sim::Vec2 seen) const;
    [[nodiscard]] protocol::StateMessage opponent_view();
    void compose(std::uint32_t tick, sim::PlayerInput pressed);

    int player_;
    int opponent_;
    Settings settings_;

    std::map<std::uint32_t, protocol::StateMessage> states_;  // Received, by tick.
    std::deque<Unconfirmed> unconfirmed_;  // Own keys the server has not played.
    sim::PlayerInput opponent_guess_;      // The opponent's last known keys.
    sim::State predicted_;

    // Tick of the state the opponent is shown from, if every state arrived in
    // time. Set by the first state, then one more each tick, unless
    // follow_states() moves it.
    std::int64_t opponent_tick_ = -1;

    // Under Pace::kFollow. The fewest ticks a newest state arrived ahead of
    // opponent_tick_ since the last look (kNoLead: none arrived); looks in a
    // row that found every one well ahead; whether a tick is to be stepped
    // over; waits in a row without a newer state.
    static constexpr std::int64_t kNoLead = INT64_MAX;
    std::int64_t lead_ = kNoLead;
    int ticks_since_look_ = 0;
    int ahead_looks_ = 0;
    bool step_wanted_ = false;
    int hold_run_ = 0;

    Screen screen_;
    ClientMetrics metrics_;
};

}  // namespace methods
