#include <doctest/doctest.h>

#include <set>

#include "sim/sim.hpp"

using namespace sim;

TEST_CASE("equal states have equal hashes") {
    CHECK(hash_state(initial_state()) == hash_state(initial_state()));
}

TEST_CASE("every field changes the hash") {
    std::set<std::uint64_t> hashes{hash_state(initial_state())};
    std::size_t variants = 1;
    const auto add = [&](auto change) {
        State state = initial_state();
        change(state);
        hashes.insert(hash_state(state));
        ++variants;
    };

    add([](State& s) { s.rules.weapon = Weapon::kHitscan; });
    add([](State& s) { s.rules.arena = Arena::kWalls; });
    add([](State& s) { ++s.tick; });
    add([](State& s) { ++s.round; });
    for (std::size_t p = 0; p < kPlayerCount; ++p) {
        add([p](State& s) { ++s.players[p].position.x; });
        add([p](State& s) { ++s.players[p].position.y; });
        add([p](State& s) { s.players[p].facing.x = 0; });
        add([p](State& s) { s.players[p].facing.y = 1; });
        add([p](State& s) { ++s.players[p].cooldown; });
        add([p](State& s) { ++s.players[p].score; });
        for (std::size_t b = 0; b < kMaxBulletsPerPlayer; ++b) {
            add([p, b](State& s) { ++s.bullets[p][b].position.x; });
            add([p, b](State& s) { ++s.bullets[p][b].position.y; });
            add([p, b](State& s) { ++s.bullets[p][b].velocity.x; });
            add([p, b](State& s) { ++s.bullets[p][b].velocity.y; });
            add([p, b](State& s) { s.bullets[p][b].active = true; });
        }
        add([p](State& s) { s.shots[p].fired = true; });
        add([p](State& s) { ++s.shots[p].from.x; });
        add([p](State& s) { ++s.shots[p].from.y; });
        add([p](State& s) { ++s.shots[p].aim.x; });
        add([p](State& s) { ++s.shots[p].aim.y; });
        add([p](State& s) { s.shots[p].hit = true; });
    }

    CHECK(hashes.size() == variants);
}
