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
    // time. Set by the first state, then one more each tick.
    std::int64_t opponent_tick_ = -1;

    Screen screen_;
    ClientMetrics metrics_;
};

}  // namespace methods
