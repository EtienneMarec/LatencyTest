#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "methods/client.hpp"
#include "methods/server.hpp"
#include "methods/settings.hpp"
#include "net/simulated_network.hpp"
#include "sim/sim.hpp"
#include "util/random.hpp"

namespace methods {

// Measured the same way for every method. 1 tick = 16.7 ms.
struct PlayerMetrics {
    // About this player's key changes: the ticks until their own screen showed
    // them, and until the opponent's screen showed them.
    std::vector<int> own_delays;
    std::vector<int> opponent_delays;

    // About this player's screen. A jump is a circle moving more than twice
    // its speed in one tick, a new round aside.
    int own_jumps = 0;
    int opponent_jumps = 0;
    // When this player was hit, as their screen shows it: the distance from
    // their circle to the nearest opponent bullet on the tick before, in
    // pixels. Hits with no opponent bullet on screen are only counted.
    std::vector<double> hit_gaps;
    int hits_without_bullet = 0;
    // Hits shown, then taken back when news from the server came.
    int undone_hits = 0;
    // For each opponent bullet that appeared, its distance to the opponent's
    // circle, in pixels. A bullet starts at the centre of its shooter.
    std::vector<double> spawn_gaps;
};

// Two players, a server and the networks between them, run tick by tick with
// the method chosen in the settings. Measures what each player sees.
class Session {
public:
    Session(const net::Conditions& conditions, std::uint64_t seed, const Settings& settings);

    // One tick of time for everyone: clients send the keys held now, the server
    // plays a tick unless the match is over, and the clients receive what has
    // arrived. Keep calling after the end: late packets still come in.
    void tick(const sim::Inputs& pressed);

    [[nodiscard]] const Settings& settings() const { return settings_; }
    [[nodiscard]] std::uint32_t elapsed_ticks() const { return elapsed_ticks_; }
    [[nodiscard]] const sim::State& server_state() const { return server_.state(); }
    // The inputs the server played its last tick with.
    [[nodiscard]] const sim::Inputs& server_inputs() const { return server_.inputs(); }
    [[nodiscard]] const ServerMetrics& server_metrics(int player) const {
        return server_.metrics(player);
    }
    [[nodiscard]] const sim::State& screen(int player) const {
        return clients_[player]->screen().state;
    }
    [[nodiscard]] const Screen& view(int player) const { return clients_[player]->screen(); }
    [[nodiscard]] const PlayerMetrics& metrics(int player) const { return players_[player].metrics; }
    [[nodiscard]] const ClientMetrics& client_metrics(int player) const {
        return clients_[player]->metrics();
    }
    // Key changes of this player not yet seen on their own screen, and on the
    // opponent's.
    [[nodiscard]] std::size_t unmeasured_own(int player) const {
        return players_[player].waiting_own.size();
    }
    [[nodiscard]] std::size_t unmeasured_opponent(int player) const {
        return players_[player].waiting_opponent.size();
    }
    [[nodiscard]] const net::Stats& stats_to_server(int player) const {
        return networks_[player].stats(kClient);
    }
    [[nodiscard]] const net::Stats& stats_to_client(int player) const {
        return networks_[player].stats(kServer);
    }

private:
    Session(const net::Conditions& conditions, util::Random seeds, const Settings& settings);

    // Machine numbers on each player's network.
    static constexpr int kServer = 0;
    static constexpr int kClient = 1;

    struct Player {
        protocol::InputMessage sent;  // The last one: its inputs are the history.
        // Every key pressed, by client tick minus one. For measuring only.
        std::vector<sim::PlayerInput> pressed;
        // Ticks of key changes not yet seen.
        std::deque<std::uint32_t> waiting_own;
        std::deque<std::uint32_t> waiting_opponent;
        // For each player, the newest client tick whose keys this player's
        // screen shows as they were pressed.
        std::array<std::uint32_t, sim::kPlayerCount> seen{};
        Screen last_screen;  // The screen of the tick before.
        int last_times_hit = 0;
        PlayerMetrics metrics;
    };

    void send_keys(int player, sim::PlayerInput pressed);
    void run_server();
    void receive_states(int player);
    void measure_delays(int viewer);
    void measure_screen(int viewer);

    Settings settings_;
    std::uint32_t elapsed_ticks_ = 0;
    Server server_;
    std::array<std::unique_ptr<Client>, sim::kPlayerCount> clients_;
    std::array<Player, sim::kPlayerCount> players_;
    std::array<net::SimulatedNetwork, sim::kPlayerCount> networks_;
};

}  // namespace methods
