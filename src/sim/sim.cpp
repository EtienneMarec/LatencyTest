#include "sim/sim.hpp"

namespace sim {

State step(const State& state, const Inputs& /*inputs*/) {
    State next = state;
    ++next.tick;
    return next;
}

}  // namespace sim
