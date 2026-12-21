#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include "methods/client.hpp"
#include "methods/rollback.hpp"
#include "methods/server.hpp"
#include "methods/settings.hpp"
#include "net/simulated_network.hpp"
#include "sim/sim.hpp"
#include "util/random.hpp"

namespace methods {

// Measured the same way for every method. 1 tick = 16.7 ms.
// Why a shot seen on target was refused (see PlayerMetrics::refused_by_cause).
enum RefusalCause : int {
    kShooterElsewhere = 0,  // From the server's shooter, the target as shown is missed.
    kTargetElsewhere = 1,   // From the shown shooter, the server's target is missed.
    kBothElsewhere = 2,     // Either change alone misses.
    kTogether = 3,          // Each change alone still hits; only both together miss.
};

struct PlayerMetrics {
    // About this player's key changes: the ticks until their own screen showed
    // them, and until the opponent's screen showed them.
    std::vector<int> own_delays;
    std::vector<int> opponent_delays;

    // About this player's screen. A jump is a circle moving more than twice
    // its speed in one tick, a new round aside.
    int own_jumps = 0;
    int opponent_jumps = 0;
    // How far the opponent's circle moved in each of their jumps, in pixels.
    std::vector<double> opponent_jump_sizes;
    // The longest freeze of the opponent on this screen: the most ticks in a
    // row in which what it shows of them came from no newer key of theirs.
    // Not counted before the first key arrives. Losses make short ones; a
    // stall makes one about as long as itself. The server's copy of a missing
    // key counts as that key, so with a server only the stalls on the way
    // down to this screen count; with rollback, those on the opponent's way
    // too. What the screen does meanwhile depends on the method: the
    // opponent stands still, or is guessed, then jumps.
    int longest_freeze = 0;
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

    // This player's instant shots, judged in the real game. A shot was seen on
    // target if, on the frame this player's screen showed when they pressed,
    // the ray from their circle along their aim met the opponent's circle.
    int shots = 0;
    int shots_hit = 0;
    int shots_seen_hit = 0;
    int seen_refused = 0;    // Seen on target, but missed.
    int unseen_given = 0;    // Seen off target, but hit.
    int shots_unjudged = 0;  // Pressed on a frame of an earlier round.
    // Seen on target but missed, by what differs between the shooter's screen
    // and the server: from where the server fired the ray (the shooter's own
    // position), where it looked for the target, both, or neither alone.
    // Index with RefusalCause.
    std::array<int, 4> refused_by_cause{};
    // Under rewind: shots tested in the past, and how many ticks back each.
    // Shots dropped for an earlier round are in ServerMetrics.
    int shots_rewound = 0;
    std::vector<int> rewind_ticks;

    // Hits on this player as their screen shows them, and those with the
    // whole circle hidden from the shooter by a wall, both as shown on the
    // frame before. For those, how many ticks they had been hidden. A hit a
    // rollback adds to a round the screen already left is not judged.
    int hits_taken = 0;
    int hits_behind_cover = 0;
    std::vector<int> cover_ticks;

    // The same, one event at a time, to find a disputed shot. Ticks are the
    // session's (elapsed_ticks), rounds the game's round counter.
    struct ShotEvent {
        std::uint32_t pressed_tick = 0;  // When the shooter pressed.
        std::uint32_t judged_tick = 0;   // When the real game played the shot.
        std::uint16_t round = 0;         // The real game's round.
        bool seen = false;
        bool hit = false;
    };
    struct HitTakenEvent {
        std::uint32_t tick = 0;     // When this player's screen showed the hit.
        std::uint16_t round = 0;    // The round the screen showed before it.
        bool behind_cover = false;  // Counted in hits_behind_cover.
        int hidden_ticks = 0;
    };
    // This player's judged shots that were seen on target or hit.
    std::vector<ShotEvent> shot_events;
    std::vector<HitTakenEvent> hit_taken_events;

    // In the duel arenas (peek, crossing): for each round, the first tick
    // this player's screen showed a clear line between the two players, the
    // test the duelist bots react to. Counted only once both circles shown
    // come from the same round: at a round start, a screen can still show the
    // opponent where they were in the round before. A round this screen never
    // saw the opponent in has no event.
    struct SightEvent {
        std::uint16_t round = 0;  // The round counter of the screen's own circle.
        std::uint32_t tick = 0;   // The session's tick.
    };
    std::vector<SightEvent> sight_events;

    // Rounds of the real game by this player's role (sim::mover): [0] moving,
    // [1] holding. In arenas without roles, player 0 counts as moving.
    std::array<int, 2> rounds{};
    std::array<int, 2> rounds_won{};
};

// Two players and the networks between them, run tick by tick with the method
// chosen in the settings: through a server, or peer to peer for rollback.
// Measures what each player sees.
// The time one machine spent on one tick of its own work, and for a rollback
// peer, how many ticks it played again during that tick (0 if none).
struct WorkSample {
    std::int64_t nanoseconds;
    int replayed_ticks;
};

// A clock in nanoseconds, given by the caller to time the machines' work.
using WorkClock = std::int64_t (*)();

using PlayerConditions = std::array<net::Conditions, sim::kPlayerCount>;

class Session {
public:
    // The machines whose work can be timed: the two players', then the server.
    static constexpr int kServerMachine = 2;

    // The same network for both players.
    Session(const net::Conditions& conditions, std::uint64_t seed, const Settings& settings);
    // One network per player. With a server, conditions[N] applies both ways
    // between player N and the server. With rollback, the two peers share one
    // link: conditions[N] applies to the packets player N sends, so its round
    // trip is the mean of the two (equal conditions give the same link as
    // above).
    Session(const PlayerConditions& conditions, std::uint64_t seed, const Settings& settings);

    // One tick of time for everyone: clients send the keys held now, the server
    // plays a tick unless the match is over, and the clients receive what has
    // arrived. With rollback, each peer sends its keys to the other, then plays
    // with what has arrived. Keep calling after the end: late packets still
    // come in.
    void tick(const sim::Inputs& pressed);

    // From now on, times each machine's work at every tick with this clock.
    // Without a clock nothing is timed, and the session reads no clock at all.
    void time_work(WorkClock clock) { clock_ = clock; }
    // One sample per tick the machine worked, once time_work was called. The
    // server does not work with rollback.
    [[nodiscard]] const std::vector<WorkSample>& work(int machine) const { return work_[machine]; }

    [[nodiscard]] const Settings& settings() const { return settings_; }
    [[nodiscard]] std::uint32_t elapsed_ticks() const { return elapsed_ticks_; }
    // The game as it really is: the server's, or with rollback, which has no
    // server, the game played with every key taken so far, without a network.
    [[nodiscard]] const sim::State& true_state() const {
        return settings_.method == Method::kRollback ? reference_ : server_.state();
    }
    [[nodiscard]] const sim::State& server_state() const { return server_.state(); }
    // The inputs the server played its last tick with.
    [[nodiscard]] const sim::Inputs& server_inputs() const { return server_.inputs(); }
    [[nodiscard]] const ServerMetrics& server_metrics(int player) const {
        return server_.metrics(player);
    }
    [[nodiscard]] const sim::State& screen(int player) const { return view(player).state; }
    [[nodiscard]] const Screen& view(int player) const {
        return peers_[player] ? peers_[player]->screen() : clients_[player]->screen();
    }
    [[nodiscard]] const PlayerMetrics& metrics(int player) const { return players_[player].metrics; }
    // The same first sights in the real game, one per round of a duel arena.
    // The tick is when that game tick is due: the session's tick the server
    // played it at, or with rollback, the game tick itself (each peer plays
    // game tick T at its own tick T).
    [[nodiscard]] const std::vector<PlayerMetrics::SightEvent>& true_sights() const {
        return true_sights_;
    }
    [[nodiscard]] const ClientMetrics& client_metrics(int player) const {
        return peers_[player] ? peers_[player]->metrics() : clients_[player]->metrics();
    }
    // Rollback only.
    [[nodiscard]] const RollbackPeer& peer(int player) const { return *peers_[player]; }
    // Rollback only. See RollbackPeer::inject_desync_for_test.
    void inject_desync_for_test(int player) { peers_[player]->inject_desync_for_test(); }
    // Key changes of this player not yet seen on their own screen, and on the
    // opponent's.
    [[nodiscard]] std::size_t unmeasured_own(int player) const {
        return players_[player].waiting_own.size();
    }
    [[nodiscard]] std::size_t unmeasured_opponent(int player) const {
        return players_[player].waiting_opponent.size();
    }
    // What happened to the packets this player sent, and to the ones sent to
    // them: by the server, or with rollback by the other peer.
    [[nodiscard]] const net::Stats& stats_to_server(int player) const {
        return rollback() ? networks_[0].stats(player) : networks_[player].stats(kClient);
    }
    [[nodiscard]] const net::Stats& stats_to_client(int player) const {
        return rollback() ? networks_[0].stats(1 - player) : networks_[player].stats(kServer);
    }

private:
    Session(const PlayerConditions& conditions, util::Random seeds, const Settings& settings);

    // Machine numbers on each player's network. With rollback, only network 0
    // is used, between the two peers: machine N is player N.
    static constexpr int kServer = 0;
    static constexpr int kClient = 1;

    [[nodiscard]] bool rollback() const { return settings_.method == Method::kRollback; }
    // Whether shots are sent with the screen's verdict: prediction under claim.
    [[nodiscard]] bool claims() const {
        return settings_.method == Method::kPrediction && settings_.hit_rule == HitRule::kClaim &&
               settings_.rules.weapon == sim::Weapon::kHitscan;
    }

    struct Frame {
        sim::Vec2 own;
        sim::Vec2 opponent;
        std::uint16_t round;
    };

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
        // Rollback: by game tick, the keys played at that tick and the client
        // tick they were pressed at (0 for the empty keys of the first ticks).
        std::vector<sim::PlayerInput> played;
        std::vector<std::uint32_t> pressed_at;
        std::uint32_t newest_played = 0;
        Screen last_screen;  // The screen of the tick before.
        int last_times_hit = 0;
        // What the screen showed at the end of each tick, the start at 0.
        std::vector<Frame> frames;
        int hidden_ticks = 0;  // Ticks this player has been hidden so far.
        int freeze_run = 0;  // Ticks without a newer key of the opponent shown.
        // The round of the last sight event recorded, if any.
        std::optional<std::uint16_t> sight_round;
        PlayerMetrics metrics;
    };

    void record_keys(int player, sim::PlayerInput pressed);
    void send_keys(int player, sim::PlayerInput pressed);
    void run_server();
    void receive_states(int player);
    void run_peers(const sim::Inputs& pressed);
    void advance_reference();
    [[nodiscard]] std::uint32_t client_tick(int player, std::uint32_t shown_tick) const;
    void measure_delays(int viewer);
    void measure_screen(int viewer);
    void record_frame(int viewer);
    // One tick of the real game, from `before` to `after`, played with the
    // keys each player pressed at client_ticks[i] (0: none), each shot
    // looking for its target where `context` says (empty: the present).
    void judge_real_tick(const sim::State& before, const sim::State& after,
                         const std::array<std::uint32_t, sim::kPlayerCount>& client_ticks,
                         const sim::HitContext& context = {});
    [[nodiscard]] std::int64_t read_clock() const { return clock_ != nullptr ? clock_() : 0; }
    void record_work(int machine, std::int64_t nanoseconds, int replayed_ticks = 0);

    Settings settings_;
    std::uint32_t elapsed_ticks_ = 0;
    Server server_;
    std::array<std::unique_ptr<Client>, sim::kPlayerCount> clients_;  // Null with rollback.
    std::array<std::unique_ptr<RollbackPeer>, sim::kPlayerCount> peers_;  // Rollback only.
    sim::State reference_;  // Rollback only: see true_state().
    std::array<Player, sim::kPlayerCount> players_;
    std::array<net::SimulatedNetwork, sim::kPlayerCount> networks_;
    WorkClock clock_ = nullptr;
    std::array<std::vector<WorkSample>, sim::kPlayerCount + 1> work_;
    std::vector<PlayerMetrics::SightEvent> true_sights_;
};

}  // namespace methods
