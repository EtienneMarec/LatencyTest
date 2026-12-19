#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>

#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace methods {

struct ServerMetrics {
    // Ticks played with a copy of the previous input, because the right one had
    // not arrived in time. That input is then never played.
    int missing_inputs = 0;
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
class Server {
public:
    explicit Server(int buffer_ticks, sim::Rules rules = {})
        : buffer_ticks_(buffer_ticks), state_(sim::initial_state(rules)) {}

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
        ServerMetrics metrics;
    };

    // The input to play now, and moves to the next one.
    sim::PlayerInput take(int player);

    int buffer_ticks_;
    sim::State state_;
    sim::Inputs inputs_{};
    std::array<Queue, sim::kPlayerCount> queues_;
};

}  // namespace methods
