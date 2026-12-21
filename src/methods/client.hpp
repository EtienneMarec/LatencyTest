#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace methods {

// What one player sees during one tick.
struct Screen {
    // With prediction, the player's own circle is at state.tick, and the
    // opponent at opponent_tick, in the past.
    sim::State state = sim::initial_state();
    std::uint32_t opponent_tick = 0;
    // For each player, the client tick of the newest input that what is shown
    // of them comes from, and that input. Used to measure delays only.
    std::array<std::uint32_t, sim::kPlayerCount> input_ticks{};
    sim::Inputs inputs{};
    // How many times the viewer has been hit, as far as the state their own
    // circle comes from knows. Used to measure hits only.
    std::uint16_t times_hit = 0;
    // For each player, the rounds played in the state their circle comes
    // from. Used to tell a new round from a jump.
    std::array<int, sim::kPlayerCount> rounds{};
    // The round counter of the state the viewer's own circle comes from.
    std::uint16_t own_round = 0;
};

// Rounds played so far: each hit starts a new one.
[[nodiscard]] inline int rounds_played(const sim::State& state) {
    int rounds = 0;
    for (const sim::Player& player : state.players) {
        rounds += player.score;
    }
    return rounds;
}

struct ClientMetrics {
    // Prediction and rollback: for each correction, how far the player's own circle moved
    // from where it would have been without news from the server, in pixels.
    std::vector<double> corrections;
    // Prediction: ticks where the opponent was not shown at the next tick,
    // because no state for that tick had arrived yet.
    int opponent_holds = 0;
    // Prediction: ticks where the opponent was shown between two states
    // received, because the state of that tick was lost or late.
    int opponent_interpolated = 0;
    // Prediction under Pace::kFollow: ticks by which the opponent was moved
    // back, because the state to show had not arrived, and forward, because
    // the states stayed well ahead.
    int pace_holds = 0;
    int pace_steps = 0;
    // Rollback: for each return to the past, the number of ticks played again.
    std::vector<int> rollbacks;
    // Rollback: ticks where the player waited instead of playing a tick,
    // because it had played as many ticks with guessed keys as allowed
    // (limit), or because it ran ahead of the opponent (sync).
    int limit_waits = 0;
    int sync_waits = 0;
    // Adaptive: each change of the input delay, at the peer's own tick
    // (keys taken so far) when it was made.
    struct DelayChange {
        std::uint32_t frame = 0;
        int from = 0;
        int to = 0;
    };
    std::vector<DelayChange> delay_changes;
    // Adaptive: every round trip to the other peer measured, in ticks.
    std::vector<int> round_trips;
    // Adaptive with smoothing: for each tick the opponent glided, how far the
    // screen showed them from where the peer's game had them, in pixels.
    std::vector<double> glide_offsets;
};

// The part of a method that runs on a player's machine, after its keys have
// been sent: it turns what arrived from the server into a screen.
class Client {
public:
    virtual ~Client() = default;

    // Called once per tick, with the keys pressed during this client tick
    // and the state messages that arrived, in arrival order.
    virtual void update(std::uint32_t tick, sim::PlayerInput pressed,
                        std::span<const protocol::StateMessage> received) = 0;

    // What the screen says of a shot pressed now, before update(): under
    // HitRule::kClaim, sent with the keys. None without prediction.
    [[nodiscard]] virtual protocol::Claim claim(sim::PlayerInput /*pressed*/) const { return {}; }

    [[nodiscard]] virtual const Screen& screen() const = 0;
    [[nodiscard]] virtual const ClientMetrics& metrics() const = 0;
};

}  // namespace methods
