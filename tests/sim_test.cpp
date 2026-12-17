#include <doctest/doctest.h>

#include "sim/sim.hpp"

TEST_CASE("step advances the simulation by exactly one tick") {
    const sim::State before{.tick = 41};

    const sim::State after = sim::step(before, sim::Inputs{});

    CHECK(after.tick == 42);
    CHECK(before.tick == 41);
}
