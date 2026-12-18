#include "methods/naive.hpp"

#include <algorithm>

#include "protocol/messages.hpp"

namespace methods {

Naive::Naive(const net::Conditions& conditions, std::uint64_t seed, const Settings& settings)
    : Naive(conditions, util::Random(seed), settings) {}

Naive::Naive(const net::Conditions& conditions, util::Random seeds, const Settings& settings)
    : server_(settings.buffer_ticks), networks_{{{conditions, seeds.next()}, {conditions, seeds.next()}}} {}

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

// The client sends the keys held now at every tick, changed or not, with the
// ones of its previous ticks: a lost packet is made up for by the next one.
void Naive::send_keys(int player, sim::PlayerInput pressed) {
    Client& client = clients_[player];
    const sim::PlayerInput previous = client.pressed.empty() ? sim::PlayerInput{} : client.pressed.back();
    if (pressed != previous) {
        client.waiting_changes.push_back(elapsed_ticks_);
    }
    client.pressed.push_back(pressed);
    protocol::InputMessage& message = client.sent;
    for (int i = protocol::kInputHistory - 1; i > 0; --i) {
        message.inputs[i] = message.inputs[i - 1];
    }
    message.inputs[0] = pressed;
    message.tick = elapsed_ticks_;
    message.count = static_cast<std::uint8_t>(
        std::min<std::uint32_t>(elapsed_ticks_, protocol::kInputHistory));
    networks_[player].endpoint(kClient).send(protocol::encode(message));
}

void Naive::run_server() {
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        net::Transport& endpoint = networks_[player].endpoint(kServer);
        while (const auto packet = endpoint.receive()) {
            if (const auto message = protocol::decode_input(*packet)) {
                server_.receive(player, *message);
            }
        }
    }
    const auto bytes = protocol::encode(server_.tick());
    for (net::SimulatedNetwork& network : networks_) {
        network.endpoint(kServer).send(bytes);
    }
}

// The screen shows the newest state received, as it is.
//
// A key change counts as seen once the server says it played the input of
// that tick or a later one, and that this input is the one pressed: when an
// input came too late, the server played a copy of the previous one instead.
void Naive::receive_state(int player) {
    Client& client = clients_[player];
    net::Transport& endpoint = networks_[player].endpoint(kClient);
    while (const auto packet = endpoint.receive()) {
        const auto message = protocol::decode_state(*packet);
        if (!message || message->state.tick <= client.screen.tick) {
            continue;  // Damaged, duplicated, or overtaken by a newer state.
        }
        client.screen = message->state;
        const std::uint32_t played = message->input_ticks[player];
        if (played != 0 && message->inputs[player] == client.pressed[played - 1]) {
            client.on_screen = std::max(client.on_screen, played);
        }
    }
    while (!client.waiting_changes.empty() &&
           client.waiting_changes.front() <= client.on_screen) {
        client.metrics.delays.push_back(
            static_cast<int>(elapsed_ticks_ - client.waiting_changes.front()));
        client.waiting_changes.pop_front();
    }
}

}  // namespace methods
