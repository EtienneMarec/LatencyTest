#pragma once

#include <cstdint>

#include "sim/sim.hpp"

namespace methods {

enum class Method : std::uint8_t {
    kNaive,       // The screen shows the newest state from the server.
    kPrediction,  // Own keys played at once; the opponent shown in the past.
    kRollback,    // No server: each player plays the whole game, guesses the
                  // opponent's keys and plays again the ticks guessed wrong.
    kAdaptive,    // Rollback whose input delay follows the round trip, and
                  // whose screen glides the opponent after a correction.
};

// Whether the method has no server: two peers that each play the whole game.
[[nodiscard]] constexpr bool peer_to_peer(Method method) {
    return method == Method::kRollback || method == Method::kAdaptive;
}

[[nodiscard]] constexpr const char* name(Method method) {
    switch (method) {
        case Method::kNaive:
            return "naive";
        case Method::kPrediction:
            return "prediction";
        case Method::kRollback:
            return "rollback";
        case Method::kAdaptive:
            return "adaptive";
    }
    return "?";
}

// Adaptive with slow bullets: when the input delay is chosen. With instant
// shots it is chosen again at every round start either way.
enum class Adapt : std::uint8_t {
    kOnce,    // Once, after one second.
    kFollow,  // After one second, then looked at again every second.
};

[[nodiscard]] constexpr const char* name(Adapt adapt) {
    return adapt == Adapt::kFollow ? "follow" : "once";
}

// Naive and prediction: whether the server keeps the pace set by each
// player's first keys, or follows when their keys arrive later or sooner.
// Prediction's client does the same with the states it shows the opponent from.
enum class Pace : std::uint8_t {
    kOnce,    // Set by the first keys received, for the whole match.
    kFollow,  // A queue whose keys are late waits; one well ahead skips a key.
};

[[nodiscard]] constexpr const char* name(Pace pace) {
    return pace == Pace::kFollow ? "follow" : "once";
}

// How the server judges an instant shot. Naive and rollback ignore it.
enum class HitRule : std::uint8_t {
    kPresent,  // Against the opponent where the server has them now.
    kRewind,   // Against the opponent where the shooter's screen showed them
               // (the input's view tick), if at most rewind_limit_ticks old.
    kClaim,    // The shooter's screen says hit or miss; a hit is checked
               // against the server's past, and may come from a shooter who
               // died within the trade window. See Server.
    kThreshold,  // As kRewind for a player whose round trip, as the server
                 // measures it, is at most rewind_threshold_ticks; as
                 // kPresent for the others.
    kPerShot,    // As kRewind, unless the target is hidden on their own
                 // screen as the server can rebuild it: then as kPresent.
};

[[nodiscard]] constexpr const char* name(HitRule rule) {
    switch (rule) {
        case HitRule::kPresent:
            return "present";
        case HitRule::kRewind:
            return "rewind";
        case HitRule::kClaim:
            return "claim";
        case HitRule::kThreshold:
            return "threshold";
        case HitRule::kPerShot:
            return "per_shot";
    }
    return "?";
}

// How the server checks a hit claimed by the shooter's screen (HitRule::kClaim).
struct ClaimRule {
    // The oldest screen honoured: 48 ticks, 800 ms, Hunt: Showdown's first
    // value (not verified).
    int limit_ticks = 48;
    // How far, in pixels, the opponent claimed may be from where the server's
    // past had them on that screen: 8, two ticks of walking.
    int tolerance_px = 8;
    // How long after the shooter's death a hit they claimed still scores: 4
    // ticks, 75 ms rounded down, Hunt: Showdown's value since 2024 (not
    // verified). The shooter scores, and no new round starts.
    int trade_window_ticks = 4;
};

// With prediction, each screen mixes two moments: the player's own circle is
// in the present, the opponent's in the past. Bullets can follow either.
enum class BulletView : std::uint8_t {
    kOwnPredicted,  // Mine in the present, the opponent's in the past with them.
    kAllPredicted,  // All in the present.
};

// What can be tuned in a method, the network aside.
struct Settings {
    Method method = Method::kPrediction;
    // The game itself: weapon and arena. Every machine plays the same rules.
    sim::Rules rules{};
    // How long the server keeps inputs before playing them, in ticks. See
    // Server.
    int buffer_ticks = 2;
    // Prediction: how far behind the newest state received the opponent is
    // shown, in ticks, so that a late or lost state can be waited for or
    // filled in. 3 is the smallest with no opponent jump at the target
    // conditions (docs/journal.md, step 4).
    int interpolation_ticks = 3;
    // All in the present by default: a bullet then touches the player it
    // hits, at the cost of appearing ahead of the opponent who fires it.
    BulletView bullets = BulletView::kAllPredicted;
    // Prediction: how the server judges instant shots, and how far back
    // rewind may look. 12 ticks is 200 ms, the value published for CS2
    // (not verified).
    HitRule hit_rule = HitRule::kPresent;
    int rewind_limit_ticks = 12;
    // Under kThreshold: the longest round trip compensated. 8 ticks is
    // 140 ms rounded down, the top of the 100 to 140 ms published for
    // Rainbow Six Siege (not verified).
    int rewind_threshold_ticks = 8;
    ClaimRule claim{};
    // Rollback: ticks between a key press and the game tick it is played at.
    // Each one delays the player's own keys, and gives the opponent's keys one
    // more tick to arrive before they are needed. 2 was chosen after the
    // measures at the target conditions (docs/journal.md, step 5).
    int input_delay_ticks = 2;
    // Adaptive: the ticks of the opponent's keys a player accepts to guess.
    // Each peer sets its own input delay to the one-way trip it measures
    // minus this budget (0 to kMaxAdaptiveDelay), at round starts, where keys
    // have no effect. input_delay_ticks is the delay before the first change.
    // 5: delay 0 up to 150 ms round trip, where each tick of delay costs
    // refused shots; from 200 ms, a delay that keeps the guesses under
    // rollback_limit (6, the most, freezes the game 5 s a match at 200 ms).
    // docs/journal.md, step 16, the defaults.
    int guess_budget_ticks = 5;
    // Adaptive: when a correction moves the opponent on screen by more than
    // a step, the screen glides them to their place over this many ticks
    // instead. 0: they jump, as with rollback. Display only. 3: at 150 ms,
    // the opponent jumps 54 times a match instead of 308, for 1.5% of seen
    // hits refused (6 ticks: 17 hits behind cover).
    int smooth_ticks = 3;
    // Rollback: the most ticks a player may play with guessed keys. Past it,
    // the player waits for the opponent's keys. At most kMaxRollbackLimit.
    int rollback_limit = 8;
    // Rollback: player 1 starts this many ticks after player 0. Tests how the
    // players get back in step.
    int late_start_ticks = 0;
    // Rollback: whether a player that runs ahead of the other waits for it.
    // Off only to measure what it changes.
    bool time_sync = true;
    // Every method: how many of a player's latest ticks of keys each key
    // message carries, 1 to protocol::kInputHistory (8, the most). Keys to
    // the server are lost for good when that many messages in a row are;
    // a rollback peer also sends again what the other has not acknowledged.
    // Only what is encoded changes. docs/journal.md, step 17.
    int input_history_ticks = 8;
    // Adaptive with slow bullets: whether the delay follows the round trip
    // all match long (see RollbackPeer::follow_delay). docs/journal.md,
    // step 18.
    Adapt adapt = Adapt::kOnce;
    // Naive and prediction: whether the server follows a round trip that
    // changes during the match (see Server), and with prediction, whether the
    // tick the opponent is shown at does (see PredictionClient).
    // docs/journal.md, step 20.
    Pace pace = Pace::kOnce;
};

inline constexpr int kMaxRollbackLimit = 30;
inline constexpr int kMaxAdaptiveDelay = 6;

}  // namespace methods
