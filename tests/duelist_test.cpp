#include <doctest/doctest.h>

#include <set>
#include <vector>

#include "bots/duelist.hpp"
#include "sim/sim.hpp"

namespace {

constexpr sim::Arena kArenas[] = {sim::Arena::kPeek, sim::Arena::kCrossing, sim::Arena::kWalls,
                                  sim::Arena::kOpen};

sim::Rules hitscan(sim::Arena arena) {
    return {.weapon = sim::Weapon::kHitscan, .arena = arena};
}

// A whole match without a network: both screens are the game itself.
template <typename Look>
sim::State play_local(sim::Rules rules, std::uint64_t seed, Look look) {
    bots::Duelist bots(seed);
    sim::State state = sim::initial_state(rules);
    while (!sim::match_over(state)) {
        const sim::Inputs pressed = bots.next({&state, &state});
        look(state, pressed);
        state = sim::step(state, pressed);
    }
    return state;
}

}  // namespace

TEST_CASE("the aim points at the target, scaled to the longer axis") {
    const sim::Vec2 from{0, 0};
    CHECK(bots::aim_towards(from, {100, 0}) == sim::PlayerInput{0, 127, 0});
    CHECK(bots::aim_towards(from, {-100, 50}) == sim::PlayerInput{0, -127, 64});
    CHECK(bots::aim_towards(from, {100, 100}, 4, -4) == sim::PlayerInput{0, 127, 123});
    CHECK(bots::aim_towards(from, from) == sim::PlayerInput{});
}

TEST_CASE("the same seed gives the same keys") {
    for (const sim::Arena arena : kArenas) {
        std::vector<sim::Inputs> first;
        std::vector<sim::Inputs> second;
        play_local(hitscan(arena), 7, [&](const sim::State&, const sim::Inputs& in) { first.push_back(in); });
        play_local(hitscan(arena), 7, [&](const sim::State&, const sim::Inputs& in) { second.push_back(in); });
        CHECK(first == second);
    }
}

TEST_CASE("the duelist fires only in sight, after a reaction time within its bounds") {
    std::set<int> reactions;
    for (const sim::Arena arena : kArenas) {
        for (std::uint64_t seed = 1; seed <= 4; ++seed) {
            std::array<int, sim::kPlayerCount> sight_since{-1, -1};
            std::array<bool, sim::kPlayerCount> fired_in_sight{};
            int tick = 0;
            std::uint16_t round = 0;
            play_local(hitscan(arena), seed, [&](const sim::State& state, const sim::Inputs& pressed) {
                if (state.round != round) {
                    round = state.round;
                    sight_since = {-1, -1};
                }
                const bool sight = sim::clear_line(state.players[0].position,
                                                   state.players[1].position, arena);
                for (int i = 0; i < sim::kPlayerCount; ++i) {
                    const bool fire = (pressed[i].buttons & sim::kFire) != 0;
                    if (!sight) {
                        REQUIRE_FALSE(fire);
                        sight_since[i] = -1;
                        continue;
                    }
                    if (sight_since[i] < 0) {
                        sight_since[i] = tick;
                        fired_in_sight[i] = false;
                    }
                    if (fire && !fired_in_sight[i]) {
                        fired_in_sight[i] = true;
                        const int reaction = tick - sight_since[i];
                        REQUIRE(reaction >= bots::Duelist::kMinReaction);
                        REQUIRE(reaction <= bots::Duelist::kMaxReaction);
                        reactions.insert(reaction);
                    }
                }
                ++tick;
            });
        }
    }
    CHECK(reactions.size() >= 8);  // Drawn, not fixed.
}

TEST_CASE("the runner never fires, and every arena gives many rounds") {
    for (const sim::Arena arena : kArenas) {
        const sim::State end =
            play_local(hitscan(arena), 3, [&](const sim::State& state, const sim::Inputs& pressed) {
                if (arena == sim::Arena::kCrossing) {
                    const int runner = sim::mover(arena, state.round);
                    REQUIRE((pressed[runner].buttons & sim::kFire) == 0);
                }
            });
        CAPTURE(static_cast<int>(arena));
        CHECK(end.round >= 20);
        if (arena == sim::Arena::kPeek || arena == sim::Arena::kCrossing) {
            // Both roles score, or the duel would say nothing.
            CHECK(end.players[0].score > 0);
            CHECK(end.players[1].score > 0);
        }
    }
}
