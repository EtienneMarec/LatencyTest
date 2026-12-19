#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>

#include "methods/settings.hpp"
#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace methods {

struct ServerMetrics {
    // Ticks played with a copy of the previous input, because the right one had
    // not arrived in time. That input is then never played.
    int missing_inputs = 0;
    // Instant shots refused under rewind because the shooter pressed on a
    // screen of an earlier round: they had been hit, or had hit, since. A
    // dropped shot leaves no cooldown, so a held button would be refused at
    // every tick: at most one is counted per cooldown.
    int dropped_shots = 0;
};

// The server of every method that has one. It plays each player's inputs in
// order, one per tick, so that a client knows exactly which of its inputs made
// the state it receives.
//
// Inputs arrive unevenly (jitter, losses made up for by the next packet), so
// the server keeps them in a queue and plays each one a little after it could:
// the input of client tick T is played buffer_ticks after the first input
// received from that player would have let it. A larger buffer misses fewer
// inputs and adds the same delay to everything.
//
// Under HitRule::kRewind the server keeps its last states, and tests an
// instant shot against the opponent of the state the shooter was looking at.
class Server {
public:
    explicit Server(int buffer_ticks, sim::Rules rules = {},
                    HitRule hit_rule = HitRule::kPresent, int rewind_limit_ticks = 0);

    void receive(int player, const protocol::InputMessage& message);

    // Plays one tick unless the match is over, and returns what to send to
    // both clients.
    [[nodiscard]] protocol::StateMessage tick();

    [[nodiscard]] const sim::State& state() const { return state_; }
    // The inputs the last tick was played with.
    [[nodiscard]] const sim::Inputs& inputs() const { return inputs_; }
    // The client tick of the last input of this player played, 0 if none. A
    // copy played for a missing input counts as the input it stood for.
    [[nodiscard]] std::uint32_t played_tick(int player) const { return queues_[player].played; }
    // The view tick sent with that input (see InputMessage), 0 if none.
    [[nodiscard]] std::uint32_t played_view_tick(int player) const {
        return queues_[player].played_view;
    }
    [[nodiscard]] const ServerMetrics& metrics(int player) const {
        return queues_[player].metrics;
    }
    // For a shot fired in the last tick and tested in the past, how many
    // ticks back. Empty if no shot, or tested in the present.
    [[nodiscard]] std::optional<int> rewound(int player) const { return rewound_[player]; }
    // Where the last tick's shots looked for their targets; an empty target
    // means the present.
    [[nodiscard]] const sim::HitContext& context() const { return context_; }

    // States kept for rewind: one second and a little more.
    static constexpr int kKeptStates = 64;

private:
    // Inputs further ahead than this are refused, so that a wrong packet cannot
    // fill the memory.
    static constexpr std::int64_t kMaxAhead = 256;

    struct Waiting {
        sim::PlayerInput input;
        std::uint32_t view_tick;
    };

    struct Queue {
        // Client tick of the next input to play. Empty until the first input
        // arrives; zero or less while it points before the client's first tick.
        std::optional<std::int64_t> next;
        std::map<std::int64_t, Waiting> waiting;  // All at next or later.
        std::uint32_t played = 0;  // Client tick of the last input played.
        std::uint32_t played_view = 0;  // Its view tick.
        std::optional<std::uint32_t> last_dropped;  // Tick of the last one counted.
        ServerMetrics metrics;
    };

    // The input to play now, and moves to the next one.
    sim::PlayerInput take(int player);
    // The state of this tick, if kept.
    [[nodiscard]] const sim::State* kept(std::uint32_t tick) const;
    // Under rewind: where each shot looks for its target, and which shots
    // are dropped (their fire button is cleared from `inputs`).
    sim::HitContext rewind(sim::Inputs& inputs);

    int buffer_ticks_;
    HitRule hit_rule_;
    int rewind_limit_ticks_;
    sim::State state_;
    std::array<sim::State, kKeptStates> history_{};  // By tick modulo kKeptStates.
    std::uint32_t round_start_ = 0;  // Tick of the first state of this round.
    std::array<std::optional<int>, sim::kPlayerCount> rewound_{};
    sim::HitContext context_;
    sim::Inputs inputs_{};
    std::array<Queue, sim::kPlayerCount> queues_;
};

}  // namespace methods
