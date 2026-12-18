#include "bots/aimer.hpp"

#include <cstdlib>

namespace bots {

namespace {

// The one of the eight directions closest to (dx, dy): an axis is kept when
// it is at least half of the other.
std::uint8_t towards(std::int64_t dx, std::int64_t dy) {
    int buttons = 0;
    if (2 * std::llabs(dx) >= std::llabs(dy)) {
        buttons |= dx > 0 ? sim::kRight : (dx < 0 ? sim::kLeft : 0);
    }
    if (2 * std::llabs(dy) >= std::llabs(dx)) {
        buttons |= dy > 0 ? sim::kDown : (dy < 0 ? sim::kUp : 0);
    }
    return static_cast<std::uint8_t>(buttons);
}

}  // namespace

sim::Inputs Aimer::next(const std::array<const sim::State*, sim::kPlayerCount>& screens) {
    sim::Inputs inputs;
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        Held& held = held_[i];
        if (held.ticks_left == 0) {
            held.ticks_left = 6 + random_.below(15);
            if (random_.below(4) == 0) {
                // Any mix of the four directions, without firing.
                held.input.buttons = static_cast<std::uint8_t>(random_.below(16));
            } else {
                const sim::State& seen = *screens[i];
                const sim::Vec2 me = seen.players[i].position;
                const sim::Vec2 them = seen.players[1 - i].position;
                held.input.buttons = static_cast<std::uint8_t>(
                    towards(std::int64_t{them.x} - me.x, std::int64_t{them.y} - me.y) | sim::kFire);
            }
        }
        --held.ticks_left;
        inputs[i] = held.input;
    }
    return inputs;
}

}  // namespace bots
