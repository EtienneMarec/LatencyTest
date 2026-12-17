#include "methods/state_broadcast.hpp"

#include "protocol/snapshot.hpp"
#include "util/random.hpp"

namespace methods {

void ClientView::receive_all(net::Transport& transport) {
    while (const auto packet = transport.receive()) {
        const auto state = protocol::decode(*packet);
        if (state && state->tick > state_.tick) {
            state_ = *state;
        } else {
            ++stale_packets_;
        }
    }
}

StateBroadcast::StateBroadcast(const net::Conditions& conditions, std::uint64_t seed)
    : StateBroadcast(conditions, util::Random(seed)) {}

StateBroadcast::StateBroadcast(const net::Conditions& conditions, util::Random seeds)
    : networks_{{{conditions, seeds.next()}, {conditions, seeds.next()}}} {}

void StateBroadcast::tick(const sim::Inputs& inputs) {
    server_state_ = sim::step(server_state_, inputs);
    idle_tick();
}

void StateBroadcast::idle_tick() {
    ++elapsed_ticks_;
    const net::Time now{elapsed_ticks_ * 1'000'000 / sim::kTicksPerSecond};
    const auto snapshot = protocol::encode(server_state_);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        networks_[player].advance_to(now);
        networks_[player].endpoint(kServer).send(snapshot);
        views_[player].receive_all(networks_[player].endpoint(kClient));
    }
}

}  // namespace methods
