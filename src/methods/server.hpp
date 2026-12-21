#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "methods/settings.hpp"
#include "protocol/messages.hpp"
#include "sim/sim.hpp"

namespace methods {

struct ServerMetrics {
    // Ticks played with a copy of the previous input, because the right one had
    // not arrived in time. That input is then never played.
    int missing_inputs = 0;
    // Instant shots refused under rewind because the shooter pressed on a
    // screen of an earlier round: they had been hit, or had hit, since. A
    // dropped shot leaves no cooldown, so a held button would be refused at
    // every tick: at most one is counted per cooldown.
    int dropped_shots = 0;
    // Under claim: hits claimed by the shooter's screen and refused, by
    // ClaimRefusal; hits claimed by a dead shooter and given (trades); and for
    // each claimed hit whose screen the server kept, how far in pixels the
    // opponent claimed was from where the server had them.
    std::array<int, 3> claims_refused{};
    int trades = 0;
    std::vector<int> claim_gaps;
    // Every round trip measured for this player, in ticks (see
    // Server::round_trip).
    std::vector<int> round_trips;
    // Under per_shot: shots that rewind would have given, and the present
    // refused, because the target was hidden on their own screen.
    int shots_cover_refused = 0;
    // Under Pace::kFollow: ticks this player's queue waited for keys that
    // were all late (played with the previous keys, and every later key one
    // tick later), and keys skipped to bring a queue that ran ahead back.
    int pace_holds = 0;
    int pace_skips = 0;
};

// Why the server refused a claimed hit.
enum ClaimRefusal : int {
    kTooOld = 0,   // The screen is older than the limit, or no longer kept.
    kTooFar = 1,   // The opponent claimed is too far from the server's past.
    kBlocked = 2,  // From the shooter's place on the server, the shot misses.
};

// The server of every method that has one. It plays each player's inputs in
// order, one per tick, so that a client knows exactly which of its inputs made
// the state it receives.
//
// Inputs arrive unevenly (jitter, losses made up for by the next packet), so
// the server keeps them in a queue and plays each one a little after it could:
// the input of client tick T is played buffer_ticks after the first input
// received from that player would have let it. A larger buffer misses fewer
// inputs and adds the same delay to everything.
//
// Under HitRule::kRewind the server keeps its last states, and tests an
// instant shot against the opponent of the state the shooter was looking at.
// Under HitRule::kClaim the shooter's screen says hit or miss, and the server
// checks a hit against those states. Under HitRule::kThreshold a player's
// shots are judged as under rewind while their measured round trip is at most
// the threshold, and in the present otherwise. Under HitRule::kPerShot a shot
// is judged as under rewind unless its target was already behind cover on
// their own screen, as the server can rebuild it; then in the present.
//
// Under Pace::kOnce the first keys set the pace for the whole match: when a
// player's round trip grows, every key arrives after its turn. Under
// Pace::kFollow the pace follows, one tick at a time:
// - later, at once: when a key has not arrived and no later one has either,
//   the whole stream is late, so the queue waits a tick (the previous keys
//   are played again, and the key is played at the next tick) instead of
//   replacing it. A key that is missing while later ones have arrived was
//   lost, and is replaced as before. At most kMaxHoldRun ticks in a row
//   without a newer key, so that a stall does not leave the queue far
//   behind, and a stream that is late for good is still caught up with.
// - sooner, slowly: when every key received in kPaceCheckTicks has arrived
//   more than buffer_ticks before its turn, two checks in a row, the queue
//   skips one key: the first that repeats the previous one with no claim
//   and whose next key is there, so that no press, release or claimed hit
//   is lost and the skip makes no key missing.
class Server {
public:
    explicit Server(int buffer_ticks, sim::Rules rules = {},
                    HitRule hit_rule = HitRule::kPresent, int rewind_limit_ticks = 0,
                    ClaimRule claim = {}, int rewind_threshold_ticks = 0,
                    Pace pace = Pace::kOnce);

    void receive(int player, const protocol::InputMessage& message);

    // Plays one tick unless the match is over, and returns what to send to
    // both clients.
    [[nodiscard]] protocol::StateMessage tick();

    [[nodiscard]] const sim::State& state() const { return state_; }
    // The inputs the last tick was played with.
    [[nodiscard]] const sim::Inputs& inputs() const { return inputs_; }
    // The client tick of the last input of this player played, 0 if none. A
    // copy played for a missing input counts as the input it stood for.
    [[nodiscard]] std::uint32_t played_tick(int player) const { return queues_[player].played; }
    // The view tick sent with that input (see InputMessage), 0 if none.
    [[nodiscard]] std::uint32_t played_view_tick(int player) const {
        return queues_[player].played_view;
    }
    [[nodiscard]] const ServerMetrics& metrics(int player) const {
        return queues_[player].metrics;
    }
    // This player's round trip, in ticks: the median of their last
    // kRoundTripSamples measures, the upper middle one. Empty before any.
    // A measure is the ticks since the server sent the newest state the
    // client says it has, when it receives that client's keys.
    [[nodiscard]] std::optional<int> round_trip(int player) const;
    // For a shot fired in the last tick and tested in the past, how many
    // ticks back. Empty if no shot, or tested in the present.
    [[nodiscard]] std::optional<int> rewound(int player) const { return rewound_[player]; }
    // Where the last tick's shots looked for their targets; an empty target
    // means the present.
    [[nodiscard]] const sim::HitContext& context() const { return context_; }

    // States kept for rewind: one second and a little more.
    static constexpr int kKeptStates = 64;
    // Round trip measures the median is taken over: about a quarter of a
    // second at one per tick.
    static constexpr int kRoundTripSamples = 16;
    // Under Pace::kFollow: ticks between two looks at how early keys arrive,
    // and the most ticks in a row a queue waits without a newer key.
    static constexpr int kPaceCheckTicks = 30;
    static constexpr int kMaxHoldRun = 8;

private:
    // Inputs further ahead than this are refused, so that a wrong packet cannot
    // fill the memory.
    static constexpr std::int64_t kMaxAhead = 256;

    // Under Pace::kFollow: no key received since the last look.
    static constexpr std::int64_t kNoLead = INT64_MAX;

    struct Waiting {
        sim::PlayerInput input;
        std::uint32_t view_tick;
        protocol::Claim claim;
    };

    struct Queue {
        // Client tick of the next input to play. Empty until the first input
        // arrives; zero or less while it points before the client's first tick.
        std::optional<std::int64_t> next;
        std::map<std::int64_t, Waiting> waiting;  // All at next or later.
        std::uint32_t played = 0;  // Client tick of the last input played.
        std::uint32_t played_view = 0;  // Its view tick.
        protocol::Claim played_claim;   // Its claim; none for a copy.
        // The round of the last trade given: one per round at most.
        std::optional<std::uint16_t> traded_round;
        std::optional<std::uint32_t> last_dropped;  // Tick of the last one counted.
        // The newest state tick this client has sent back, and the latest
        // round trip measures, by count modulo kRoundTripSamples.
        std::uint32_t echoed = 0;
        std::array<int, kRoundTripSamples> samples{};
        int sample_count = 0;
        ServerMetrics metrics;
        // Under Pace::kFollow. The last input taken from the queue (not a
        // copy); the fewest ticks before its turn a newest key arrived since
        // the last look (kNoLead: none); looks in a row that found every key
        // well ahead; whether a key is to be skipped; waits in a row without
        // a newer key; the newest client tick received.
        sim::PlayerInput taken_input;
        std::int64_t lead = kNoLead;
        int ticks_since_look = 0;
        int ahead_looks = 0;
        bool skip_wanted = false;
        int hold_run = 0;
        std::int64_t newest = 0;
    };

    // The input to play now, and moves to the next one.
    sim::PlayerInput take(int player);
    // Under Pace::kFollow: every kPaceCheckTicks, whether to skip a key.
    void look_at_pace(Queue& queue) const;
    // The state of this tick, if kept.
    [[nodiscard]] const sim::State* kept(std::uint32_t tick) const;
    // Under rewind: where each shot looks for its target, and which shots
    // are dropped (their fire button is cleared from `inputs`). Only the
    // players marked are compensated; the others shoot in the present.
    sim::HitContext rewind(sim::Inputs& inputs,
                           std::array<bool, sim::kPlayerCount> compensated = {true, true});
    // Under per_shot: whether the shooter's opponent is hidden from the
    // shooter on the opponent's own screen, as far as the server can tell.
    [[nodiscard]] bool hidden_on_target_screen(int shooter, const sim::Inputs& inputs) const;
    // Under claim: the same, from the claims; a dead shooter's claimed hit
    // that is given is marked in traded_.
    sim::HitContext claims(sim::Inputs& inputs);
    // Why this claimed hit is refused, if it is: `seen` is the state the
    // shooter's screen showed, `shooter` where the server has the shooter.
    std::optional<ClaimRefusal> check(int player, const protocol::Claim& claim,
                                      std::uint32_t view, const sim::Player& shooter,
                                      sim::PlayerInput input);
    // Clears the fire button of shots pressed on a screen of an earlier round,
    // and counts those that would have left.
    void drop_stale(sim::Inputs& inputs, const std::array<bool, sim::kPlayerCount>& stale,
                    const sim::HitContext& context);
    int buffer_ticks_;
    HitRule hit_rule_;
    int rewind_limit_ticks_;
    ClaimRule claim_;
    int rewind_threshold_ticks_;
    Pace pace_;
    std::array<bool, sim::kPlayerCount> traded_{};
    // Under per_shot, in this tick: shots sent back to the present that a
    // rewind would have made hit, and the present does not.
    std::array<bool, sim::kPlayerCount> cover_refused_{};
    sim::State state_;
    std::array<sim::State, kKeptStates> history_{};  // By tick modulo kKeptStates.
    std::uint32_t round_start_ = 0;  // Tick of the first state of this round.
    std::array<std::optional<int>, sim::kPlayerCount> rewound_{};
    sim::HitContext context_;
    sim::Inputs inputs_{};
    std::array<Queue, sim::kPlayerCount> queues_;
};

}  // namespace methods
