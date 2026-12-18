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
    // filled in.
    int interpolation_ticks = 2;
    BulletView bullets = BulletView::kOwnPredicted;
};

}  // namespace methods
