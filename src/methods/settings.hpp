#pragma once

#include <cstdint>

namespace methods {

enum class Method : std::uint8_t {
    kNaive,       // The screen shows the newest state from the server.
    kPrediction,  // Own keys played at once; the opponent shown in the past.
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
};

}  // namespace methods
