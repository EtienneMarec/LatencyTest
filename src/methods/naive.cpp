#include "methods/naive.hpp"

#include "protocol/messages.hpp"

namespace methods {

Naive::Naive(const net::Conditions& conditions, std::uint64_t seed)
    : Naive(conditions, util::Random(seed)) {}

Naive::Naive(const net::Conditions& conditions, util::Random seeds)
    : networks_{{{conditions, seeds.next()}, {conditions, seeds.next()}}} {}

// Within one tick, things happen in this order, so that on a perfect network
// a key pressed at tick T is on screen at tick T, as in a local game.
void Naive::tick(const sim::Inputs& pressed) {
    ++elapsed_ticks_;
    const net::Time now{std::int64_t{elapsed_ticks_} * 1'000'000 / sim::kTicksPerSecond};
    for (net::SimulatedNetwork& network : networks_) {
        network.advance_to(now);
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        send_keys(player, pressed[player]);
    }
    run_server();
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        receive_state(player);
    }
}

// The client sends the keys held now at every tick, changed or not: a lost
// packet is made up for by the next one, one tick later.
void Naive::send_keys(int player, sim::PlayerInput pressed) {
    Client& client = clients_[player];
    if (pressed != client.last_pressed) {
        client.waiting_changes.push_back(elapsed_ticks_);
        client.last_pressed = pressed;
    }
    protocol::InputMessage message{.tick = elapsed_ticks_};
    message.inputs[0] = pressed;
    networks_[player].endpoint(kClient).send(protocol::encode(message));
}

// The server keeps only the newest input of each player and plays one tick
// with it. Nothing is buffered: an input that arrives late or together with a
// newer one is simply never played.
void Naive::run_server() {
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const std::uint32_t used = server_.input_ticks[player];
        std::uint32_t newest = used;
        net::Transport& endpoint = networks_[player].endpoint(kServer);
        while (const auto packet = endpoint.receive()) {
            const auto message = protocol::decode_input(*packet);
            if (message && message->tick > newest) {
                newest = message->tick;
                server_.inputs[player] = message->inputs[0];
            }
        }
        if (sim::match_over(server_.state)) {
            continue;
        }
        PlayerMetrics& metrics = clients_[player].metrics;
        if (newest > used) {
            metrics.skipped_inputs += static_cast<int>(newest - used - 1);
            server_.input_ticks[player] = newest;
        } else if (used != 0) {
            ++metrics.repeated_inputs;
        }
    }

    if (!sim::match_over(server_.state)) {
        server_.state = sim::step(server_.state, server_.inputs);
    }
    // Sent even after the end, so that both screens get the last state.
    const auto bytes = protocol::encode(
        protocol::StateMessage{.state = server_.state, .input_ticks = server_.input_ticks});
    for (net::SimulatedNetwork& network : networks_) {
        network.endpoint(kServer).send(bytes);
    }
}

// The screen shows the newest state received, as it is. A key change counts
// as seen once the server says it played an input as recent as that change.
void Naive::receive_state(int player) {
    Client& client = clients_[player];
    net::Transport& endpoint = networks_[player].endpoint(kClient);
    while (const auto packet = endpoint.receive()) {
        const auto message = protocol::decode_state(*packet);
        if (!message || message->state.tick <= client.screen.tick) {
            continue;  // Damaged, duplicated, or overtaken by a newer state.
        }
        client.screen = message->state;
        client.acknowledged = message->input_ticks[player];
    }
    while (!client.waiting_changes.empty() &&
           client.waiting_changes.front() <= client.acknowledged) {
        client.metrics.delays.push_back(
            static_cast<int>(elapsed_ticks_ - client.waiting_changes.front()));
        client.waiting_changes.pop_front();
    }
}

}  // namespace methods
