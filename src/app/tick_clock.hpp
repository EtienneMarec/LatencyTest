#pragma once

#include <algorithm>
#include <cstdint>

#include "sim/sim.hpp"

namespace app {

// Turns irregular display frames into regular simulation ticks: each frame adds
// the real time elapsed, then takes out as many whole ticks as it contains.
class TickClock {
public:
    // Returns how many ticks to simulate for this frame, often 0 or 1.
    int advance(std::int64_t elapsed_nanoseconds) {
        // After a long freeze, drop time instead of simulating it all at once,
        // which would cause the next freeze.
        pending_ += std::min(elapsed_nanoseconds, kLongestFrame) * sim::kTicksPerSecond;
        const std::int64_t ticks = pending_ / kSecond;
        pending_ %= kSecond;
        return static_cast<int>(ticks);
    }

private:
    static constexpr std::int64_t kSecond = 1'000'000'000;
    static constexpr std::int64_t kLongestFrame = kSecond / 4;

    // Counted in 1/60 of a nanosecond, so that 60 ticks last exactly a second.
    std::int64_t pending_ = 0;
};

}  // namespace app
