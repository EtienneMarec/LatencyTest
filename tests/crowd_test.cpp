#include <doctest/doctest.h>

#include <cstdlib>

#include "bench/crowd.hpp"
#include "bots/random_inputs.hpp"
#include "sim/sim.hpp"

namespace {

constexpr std::uint64_t kCrowdSeed = 19;
constexpr std::uint64_t kBotSeed = 2026;

}  // namespace

TEST_CASE("a crowd: the same keys give the same world, another seed another crowd") {
    bench::World first = bench::initial_world(300, kCrowdSeed);
    bench::World second = bench::initial_world(300, kCrowdSeed);
    const bench::World other = bench::initial_world(300, kCrowdSeed + 1);
    CHECK(bench::hash_world(first) == bench::hash_world(second));
    CHECK(bench::hash_world(first) != bench::hash_world(other));
    bots::RandomInputs bots(kBotSeed);
    for (int tick = 0; tick < 600; ++tick) {
        const sim::Inputs inputs = bots.next();
        bench::step(first, inputs);
        bench::step(second, inputs);
        REQUIRE(bench::hash_world(first) == bench::hash_world(second));
    }
    CHECK(first == second);
}

TEST_CASE("a crowd changes nothing in the game") {
    // A full match of each weapon: the game part of the world has the hashes
    // of the game played alone, round after round.
    int rounds = 0;
    for (const sim::Weapon weapon : {sim::Weapon::kBullets, sim::Weapon::kHitscan}) {
        const sim::Rules rules{.weapon = weapon, .arena = sim::Arena::kOpen};
        bench::World world = bench::initial_world(200, kCrowdSeed, rules);
        sim::State alone = sim::initial_state(rules);
        bots::RandomInputs bots(kBotSeed);
        while (!sim::match_over(alone)) {
            const sim::Inputs inputs = bots.next();
            bench::step(world, inputs);
            alone = sim::step(alone, inputs);
            REQUIRE(sim::hash_state(world.game) == sim::hash_state(alone));
        }
        rounds += alone.round;
    }
    // Rounds restart the game state: the check covers them too.
    CHECK(rounds > 0);
}

TEST_CASE("a crowd stays in the arena and bumps into itself") {
    constexpr int kBodies = 500;
    bench::World world = bench::initial_world(kBodies, kCrowdSeed);
    bots::RandomInputs bots(kBotSeed);
    long long bounces = 0;
    for (int tick = 0; tick < 600; ++tick) {
        bounces += bench::step(world, bots.next());
    }
    REQUIRE(world.crowd.size() == kBodies);
    for (const bench::Body& body : world.crowd) {
        CHECK(body.position.x >= bench::kBodyRadius);
        CHECK(body.position.x <= sim::kArenaWidth - bench::kBodyRadius);
        CHECK(body.position.y >= bench::kBodyRadius);
        CHECK(body.position.y <= sim::kArenaHeight - bench::kBodyRadius);
        CHECK(body.velocity.x != 0);
        CHECK(body.velocity.y != 0);
        CHECK(std::abs(body.velocity.x) <= bench::kBodySpeed);
        CHECK(std::abs(body.velocity.y) <= bench::kBodySpeed);
    }
    // About 2 bounces a tick per hundred bodies would already be plenty;
    // none would mean the pairs are never compared.
    CHECK(bounces > 600);
}

TEST_CASE("a crowd rollback: going back and playing again gives back the world played straight") {
    bench::World straight = bench::initial_world(150, kCrowdSeed);
    bench::Rollback rollback(straight);
    bots::RandomInputs bots(kBotSeed);
    for (int tick = 1; tick <= 400; ++tick) {
        const sim::Inputs inputs = bots.next();
        bench::step(straight, inputs);
        rollback.play(inputs);
        REQUIRE(rollback.world() == straight);
        if (tick % 7 == 0) {
            for (int depth = 1; depth <= tick && depth < static_cast<int>(bench::Rollback::kKeptWorlds);
                 depth += 5) {
                rollback.play_again(depth);
                REQUIRE(rollback.world() == straight);
            }
        }
    }
    CHECK(bench::hash_world(rollback.world()) == bench::hash_world(straight));
}

TEST_CASE("an empty crowd plays the game alone") {
    bench::World world = bench::initial_world(0, kCrowdSeed);
    sim::State alone = sim::initial_state();
    bots::RandomInputs bots(kBotSeed);
    for (int tick = 0; tick < 300; ++tick) {
        const sim::Inputs inputs = bots.next();
        CHECK(bench::step(world, inputs) == 0);
        alone = sim::step(alone, inputs);
    }
    CHECK(world.game == alone);
    CHECK(world.crowd.empty());
}
