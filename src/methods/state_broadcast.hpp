#pragma once

#include <array>
#include <cstdint>

#include "net/simulated_network.hpp"
#include "sim/sim.hpp"
#include "util/random.hpp"

namespace methods {

// What one player's screen shows: the most recent state that reached it.
class ClientView {
public:
    void receive_all(net::Transport& transport);

    [[nodiscard]] const sim::State& state() const { return state_; }
    // Packets thrown away: duplicates, or overtaken by a newer one.
    [[nodiscard]] int stale_packets() const { return stale_packets_; }

private:
    sim::State state_ = sim::initial_state();
    int stale_packets_ = 0;
};

// A server plays the game and sends every state to both players, each over a
// network of their own. The inputs reach the server directly for now: sending
// them through the network too is what will make this the naive method (step 3).
class StateBroadcast {
public:
    StateBroadcast(const net::Conditions& conditions, std::uint64_t seed);

    // Plays one tick, sends the result, delivers what has arrived.
    void tick(const sim::Inputs& inputs);

    // Lets one tick of time pass without playing: the server keeps sending its
    // last state, so both screens catch up even if packets are lost.
    void idle_tick();

    [[nodiscard]] const sim::State& server_state() const { return server_state_; }
    [[nodiscard]] const ClientView& view(int player) const { return views_[player]; }
    [[nodiscard]] const net::Stats& stats(int player) const {
        return networks_[player].stats(kServer);
    }

private:
    StateBroadcast(const net::Conditions& conditions, util::Random seeds);

    static constexpr int kServer = 0;
    static constexpr int kClient = 1;

    std::int64_t elapsed_ticks_ = 0;
    sim::State server_state_ = sim::initial_state();
    std::array<ClientView, sim::kPlayerCount> views_;
    std::array<net::SimulatedNetwork, sim::kPlayerCount> networks_;
};

}  // namespace methods
