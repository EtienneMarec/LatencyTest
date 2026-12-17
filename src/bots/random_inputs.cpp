#include "bots/random_inputs.hpp"

namespace bots {

sim::Inputs RandomInputs::next() {
    sim::Inputs inputs;
    for (std::size_t i = 0; i < held_.size(); ++i) {
        Held& held = held_[i];
        if (held.ticks_left == 0) {
            held.ticks_left = 8 + random_.below(23);
            // Any mix of the five buttons, opposite directions included.
            held.input.buttons = static_cast<std::uint8_t>(random_.below(32));
        }
        --held.ticks_left;
        inputs[i] = held.input;
    }
    return inputs;
}

}  // namespace bots
