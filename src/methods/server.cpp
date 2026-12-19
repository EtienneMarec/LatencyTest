#include "methods/server.hpp"

namespace methods {

void Server::receive(int player, const protocol::InputMessage& message) {
    Queue& queue = queues_[player];
    const std::int64_t newest = message.tick;
    if (!queue.next) {
        // The first input received sets the pace for the whole match: the
        // newest input it holds will be played buffer_ticks from now.
        queue.next = newest - buffer_ticks_;
    }
    for (int i = 0; i < message.count; ++i) {
        const std::int64_t tick = newest - i;
        // Already played or replaced: too late. try_emplace ignores duplicates.
        if (tick >= *queue.next && tick < *queue.next + kMaxAhead) {
            queue.waiting.try_emplace(tick, Waiting{message.inputs[i], message.view_ticks[i]});
        }
    }
}

sim::PlayerInput Server::take(int player) {
    Queue& queue = queues_[player];
    if (!queue.next) {
        return {};  // Nothing received yet: the player stands still.
    }
    const std::int64_t tick = (*queue.next)++;
    if (tick < 1) {
        return {};  // Waiting for the buffer to fill.
    }
    queue.played = static_cast<std::uint32_t>(tick);
    const auto found = queue.waiting.find(tick);
    if (found == queue.waiting.end()) {
        // Not here in time. Keys are held for many ticks, so the previous
        // input is the best guess. The client learns from the state it gets
        // back that this tick was played with it. The view tick stays too.
        ++queue.metrics.missing_inputs;
        return inputs_[player];
    }
    const Waiting taken = found->second;
    queue.waiting.erase(found);
    queue.played_view = taken.view_tick;
    return taken.input;
}

protocol::StateMessage Server::tick() {
    if (!sim::match_over(state_)) {
        sim::Inputs inputs;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            inputs[player] = take(player);
        }
        inputs_ = inputs;
        state_ = sim::step(state_, inputs_);
    }
    // Sent even after the end, so that both screens get the last state.
    protocol::StateMessage message{.state = state_, .inputs = inputs_};
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        message.input_ticks[player] = queues_[player].played;
    }
    return message;
}

}  // namespace methods
