#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "methods/client.hpp"
#include "methods/settings.hpp"
#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace methods {

// One player's machine with rollback. There is no server: each peer plays the
// whole game, with its own keys and the opponent's, which it receives directly.
//
// - Input delay: a key pressed now is played input_delay_ticks later, on both
//   machines.
// - Guess: when the opponent's keys for a tick have not arrived, the peer
//   assumes the opponent still holds the last keys received.
// - Rollback: the peer keeps the state of its latest ticks. When keys arrive
//   that differ from the guess, it goes back to the tick before the first wrong
//   one and plays every tick again up to the present.
//
// Ticks here are game ticks: the tick an input is played at, which is the
// peer's own count of ticks plus the input delay. The first tick is 1; the
// inputs of ticks 1 to input_delay_ticks are empty on both machines.
//
// A tick is confirmed once both players' keys are known up to it: its state can
// never change again, and both peers must have the same one. Each peer sends
// the hash of its newest confirmed state to detect a desynchronization.
//
// With Method::kAdaptive, the same peer also chooses its input delay from the
// round trip it measures (see adapt_delay), and its screen can glide the
// opponent to the place a rollback moved them to (see glide).
class RollbackPeer {
public:
    RollbackPeer(int player, const Settings& settings);

    // First half of a tick: takes the keys pressed now, unless the peer has to
    // wait (see took_keys), and returns the message to send to the other peer.
    // Nothing to send before the first input.
    [[nodiscard]] std::optional<protocol::PeerMessage> begin_tick(sim::PlayerInput pressed);
    // Second half: takes the messages from the other peer that arrived,
    // corrects the ticks guessed wrong, then plays the new tick if keys were
    // taken.
    void end_tick(std::span<const protocol::PeerMessage> received);

    // Whether the last begin_tick took the keys pressed, and the game tick
    // they are played at.
    [[nodiscard]] bool took_keys() const { return took_keys_; }
    [[nodiscard]] std::uint32_t newest_input_tick() const;
    // The keys this peer plays at that game tick, up to newest_input_tick().
    [[nodiscard]] sim::PlayerInput own_input(std::uint32_t tick) const { return own_[tick]; }
    // The input delay now, in ticks.
    [[nodiscard]] int input_delay() const { return static_cast<int>(delay_); }
    // Adaptive: the round trip to the other peer, in ticks, the median of
    // the last kRoundTripSamples measures (the upper middle one). Empty before
    // the first.
    [[nodiscard]] std::optional<int> round_trip() const;

    // The present, as this peer plays it: own keys and guessed ones.
    [[nodiscard]] const sim::State& state() const { return state_; }
    [[nodiscard]] std::uint32_t confirmed_tick() const { return confirmed_; }
    // The hash of every confirmed state: element t - 1 is tick t. A log to
    // compare with the other peer's, to find the exact tick of a desync.
    [[nodiscard]] const std::vector<std::uint64_t>& confirmed_hashes() const { return hashes_; }
    // The first confirmed tick whose hash differs from the one the other peer
    // sent, if any. Not always the first tick that differs: not every hash is
    // sent and received. confirmed_hashes() tells which.
    [[nodiscard]] std::optional<std::uint32_t> desync_tick() const { return desync_; }

    [[nodiscard]] const Screen& screen() const { return screen_; }
    [[nodiscard]] const ClientMetrics& metrics() const { return metrics_; }

    // For tests: acts as a bug that changes the game on this machine only.
    // Changes the newest confirmed state, after its hash was taken, and plays
    // the following ticks again from it. The tick after it is the first one
    // that differs between the peers.
    void inject_desync_for_test();
    // For measuring the cost of a rollback: plays the last `ticks` ticks again
    // from the state kept before them, with the same keys, as a rollback does.
    // The present does not change. At most rollback_limit ticks, and no more
    // than have been played.
    void replay_for_benchmark(int ticks);

private:
    // States kept for going back. Rollback goes back at most rollback_limit
    // ticks, and the states of the newest confirmed tick and later are needed.
    static constexpr std::uint32_t kKeptStates = 32;
    static_assert(kKeptStates > kMaxRollbackLimit + 1);
    // How often a peer checks whether it runs ahead of the other, in ticks.
    static constexpr std::uint32_t kSyncInterval = 60;
    // As the server's, since step 11: about a quarter of a second of measures.
    static constexpr int kRoundTripSamples = 16;

    [[nodiscard]] int advantage() const;
    void adapt_delay();
    void follow_delay(int wanted);
    void measure_round_trip(std::uint32_t ack);
    [[nodiscard]] sim::PlayerInput opponent_input(std::uint32_t tick) const;
    // Returns the first tick already played whose opponent keys turn out to
    // differ from the ones used, or nothing.
    std::optional<std::uint32_t> store(const protocol::PeerMessage& message);
    void compare_hash(std::uint32_t tick, std::uint64_t hash);
    void play(std::uint32_t tick);
    void play_again_from(std::uint32_t tick);
    void confirm();
    void compose();
    void glide(sim::State& shown);

    int player_;
    int opponent_;
    Settings settings_;
    bool adaptive_;
    std::uint32_t first_delay_;  // The delay of the first ticks, the same on both machines.
    std::uint32_t delay_;

    // Indexed by game tick, 0 unused, up to the end of the match.
    std::vector<sim::PlayerInput> own_;
    std::vector<sim::PlayerInput> received_;
    std::vector<std::uint8_t> known_;           // Whether received_[tick] has arrived.
    std::vector<sim::PlayerInput> used_;        // The opponent keys each tick was played with.
    std::uint32_t contiguous_;                  // Every opponent input up to it has arrived.
    std::uint32_t newest_received_;             // The opponent's newest input tick received.

    std::uint32_t own_newest_;  // The newest game tick with own keys.
    std::uint32_t frame_ = 0;  // Keys taken so far.
    bool took_keys_ = false;
    sim::State state_;
    std::array<sim::State, kKeptStates> states_{};  // By tick % kKeptStates.

    std::uint32_t confirmed_ = 0;
    std::vector<std::uint64_t> hashes_;
    std::map<std::uint32_t, std::uint64_t> pending_hashes_;  // Received, not yet confirmed here.
    std::optional<std::uint32_t> desync_;

    // Staying in step with the other peer.
    bool heard_ = false;
    std::uint32_t opponent_advantage_tick_ = 0;  // Of the message it came in.
    // The newest tick up to which the opponent has every input of this peer.
    std::uint32_t opponent_ack_ = 0;
    int opponent_advantage_ = 0;
    std::uint32_t ticks_ = 0;
    int advantage_gap_sum_ = 0;  // Over the current sync interval.
    int waits_left_ = 0;

    // Adaptive: when each own input tick was first sent, as ticks_ (0: not
    // sent), the last round trips measured, the round of the last delay
    // change (one per round at most) and, with slow bullets, the delay it is
    // lowering to, one tick at a time.
    std::vector<std::uint32_t> sent_at_;
    std::array<int, kRoundTripSamples> trips_{};
    int trip_count_ = 0;
    int changed_round_ = -1;
    int lowering_to_ = -1;
    // Adaptive::kFollow: the frame of the last look, and the delay it wanted
    // (-1: none yet).
    std::uint32_t looked_frame_ = 0;
    int last_wanted_ = -1;

    // Adaptive with smoothing: whether the last end_tick played ticks again,
    // where the screen showed the opponent and in which round, and the glide
    // under way: the offset from the game's place it started from, and how
    // many of its smooth_ticks have passed (0: none under way).
    bool corrected_ = false;
    sim::Vec2 shown_opponent_;
    int shown_rounds_ = 0;
    sim::Vec2 glide_from_;
    int glide_tick_ = 0;

    Screen screen_;
    ClientMetrics metrics_;
};

}  // namespace methods
