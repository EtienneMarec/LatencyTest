#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

#include "methods/server.hpp"
#include "methods/settings.hpp"
#include "net/simulated_network.hpp"
#include "protocol/messages.hpp"
#include "sim/sim.hpp"
#include "util/random.hpp"

namespace methods {

struct PlayerMetrics {
    // For each change of keys, the ticks until the player's screen showed a
    // state computed with them. 1 tick = 16.7 ms.
    std::vector<int> delays;
};

// The naive method. Each client sends its keys to the server, the server plays
// the game with the newest keys it has, and sends the result to both players,
// who show it as it is. Nothing is guessed, so the screen is always one round
// trip late.
class Naive {
public:
    Naive(const net::Conditions& conditions, std::uint64_t seed, const Settings& settings);

    // One tick of time for everyone: clients send the keys held now, the server
    // plays a tick unless the match is over, and the clients receive what has
    // arrived. Keep calling after the end: late packets still come in.
    void tick(const sim::Inputs& pressed);

    [[nodiscard]] std::uint32_t elapsed_ticks() const { return elapsed_ticks_; }
    [[nodiscard]] const sim::State& server_state() const { return server_.state(); }
    // The inputs the server played its last tick with.
    [[nodiscard]] const sim::Inputs& server_inputs() const { return server_.inputs(); }
    [[nodiscard]] const ServerMetrics& server_metrics(int player) const {
        return server_.metrics(player);
    }
    [[nodiscard]] const sim::State& screen(int player) const { return clients_[player].screen; }
    [[nodiscard]] const PlayerMetrics& metrics(int player) const {
        return clients_[player].metrics;
    }
    // Key changes not yet seen on screen.
    [[nodiscard]] std::size_t unmeasured_changes(int player) const {
        return clients_[player].waiting_changes.size();
    }
    [[nodiscard]] const net::Stats& stats_to_server(int player) const {
        return networks_[player].stats(kClient);
    }
    [[nodiscard]] const net::Stats& stats_to_client(int player) const {
        return networks_[player].stats(kServer);
    }

private:
    Naive(const net::Conditions& conditions, util::Random seeds, const Settings& settings);

    // Machine numbers on each player's network.
    static constexpr int kServer = 0;
    static constexpr int kClient = 1;

    struct Client {
        sim::State screen = sim::initial_state();
        protocol::InputMessage sent;  // The last one: its inputs are the history.
        // Every key pressed, by client tick minus one. For measuring only.
        std::vector<sim::PlayerInput> pressed;
        // Newest client tick whose keys are on screen as they were pressed.
        std::uint32_t on_screen = 0;
        std::deque<std::uint32_t> waiting_changes;  // Ticks of key changes.
        PlayerMetrics metrics;
    };

    void send_keys(int player, sim::PlayerInput pressed);
    void run_server();
    void receive_state(int player);

    std::uint32_t elapsed_ticks_ = 0;
    Server server_;
    std::array<Client, sim::kPlayerCount> clients_;
    std::array<net::SimulatedNetwork, sim::kPlayerCount> networks_;
};

}  // namespace methods
