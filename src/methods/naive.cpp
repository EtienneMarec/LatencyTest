#include "methods/naive.hpp"

namespace methods {

void NaiveClient::update(std::uint32_t /*tick*/, sim::PlayerInput /*pressed*/,
                         std::span<const protocol::StateMessage> received) {
    for (const protocol::StateMessage& message : received) {
        if (message.state.tick <= screen_.state.tick) {
            continue;  // Duplicated, or overtaken by a newer state.
        }
        screen_ = {.state = message.state,
                   .opponent_tick = message.state.tick,
                   .input_ticks = message.input_ticks,
                   .inputs = message.inputs,
                   .times_hit = message.state.players[1 - player_].score,
                   .rounds = {rounds_played(message.state), rounds_played(message.state)},
                   .own_round = message.state.round};
    }
}

}  // namespace methods
