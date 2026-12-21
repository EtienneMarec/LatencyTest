#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "sim/sim.hpp"

// A heavier game, for the benchmarks only. Two circles cost about 1 µs a
// tick, so rollback never runs short of time in this game; a real game
// spends far more per tick, on physics and the rest. Here a crowd of bodies
// moves beside the game and bumps into itself, so that the cost of a tick,
// and of the state to save and restore, grows with the crowd.
//
// The crowd lives outside sim::State on purpose: inside it, even empty, it
// made every copy of the state and every match slower (see the journal,
// step 19). Players, bullets and shots never see it.
namespace bench {

inline constexpr std::int32_t kBodyRadius = 4 * sim::kUnitsPerPixel;
// The fastest a body moves on each axis, per tick.
inline constexpr std::int32_t kBodySpeed = 2 * sim::kUnitsPerPixel;

struct Body {
    sim::Vec2 position;
    sim::Vec2 velocity;  // Never 0 on either axis.

    bool operator==(const Body&) const = default;
};

// The game, and the crowd beside it.
struct World {
    sim::State game;
    std::vector<Body> crowd;

    bool operator==(const World&) const = default;
};

// A new match with `bodies` bodies placed and sent off by the seed. Bodies
// may start overlapping; they only bounce when they move towards each other.
[[nodiscard]] World initial_world(int bodies, std::uint64_t seed, sim::Rules rules = {});

// Plays one tick in place: the game with sim::step, then the crowd. Every
// body moves, bounces off the arena's edges, then every pair is checked:
// two bodies that touch and move towards each other swap their velocities.
// Integers only. Returns the number of bounces between bodies.
int step(World& world, const sim::Inputs& inputs);

// Fingerprint of the whole world, field by field: the game's hash, then the
// bodies in order.
[[nodiscard]] std::uint64_t hash_world(const World& world);

// Plays a world forward and keeps the last kKeptWorlds of them, as
// RollbackPeer keeps its states, so that going back costs what it would in a
// game whose state carries the crowd: restore a saved world, then play every
// tick again and save it again.
class Rollback {
public:
    static constexpr std::uint32_t kKeptWorlds = 32;

    explicit Rollback(World start);

    // Plays the next tick with these keys and saves the world it gives.
    void play(const sim::Inputs& inputs);

    // Goes back `ticks` ticks and plays them again with the same keys, which
    // gives back the same world. 1 <= ticks < kKeptWorlds, and no more than
    // the ticks played.
    void play_again(int ticks);

    [[nodiscard]] const World& world() const { return world_; }

private:
    void step_and_save(const sim::Inputs& inputs);

    World world_;
    std::array<World, kKeptWorlds> saved_;  // By tick % kKeptWorlds.
    std::vector<sim::Inputs> inputs_;       // By tick - 1.
};

}  // namespace bench
