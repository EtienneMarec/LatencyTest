#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "sim/sim.hpp"
#include "util/random.hpp"

namespace bots {

// Plays both seats of a duel like a player with a human reaction time, each
// from their own screen. Made for the instant shot and the duel arenas.
//
// - Sight: no wall between the two centres on the bot's own screen.
// - On first sight, it waits a reaction time drawn from 9 to 18 ticks (150 to
//   300 ms), then aims at the opponent as shown, plus an error of up to
//   kAimError aim steps on each axis (redrawn when one of its shots shows),
//   and fires.
//   The aim keeps following while the cooldown runs.
// - Roles, from sim::mover for the round:
//   - kPeek: the mover walks down out of the corner; the holder stands still,
//     facing the corner;
//   - kCrossing: the mover runs across the lane, down then back up, and never
//     fires; the holder waits, facing the lane;
//   - kWalls and kOpen: both walk towards the last place they saw the
//     opponent, by the shortest way between waypoints around the walls, and
//     stop to fire on sight.
//
// Every tick draws the same number of random numbers whatever happens, so the
// luck of one player does not depend on what the other did.
class Duelist {
public:
    static constexpr int kMinReaction = 9;
    static constexpr int kMaxReaction = 18;
    static constexpr int kAimError = 4;

    explicit Duelist(std::uint64_t seed) : random_(seed) {}

    // screens[i] is what player i sees now.
    sim::Inputs next(const std::array<const sim::State*, sim::kPlayerCount>& screens);

private:
    struct Mind {
        bool started = false;
        std::uint16_t round = 0;
        bool in_sight = false;
        int reaction_left = 0;
        sim::Vec2 last_seen{};
        std::int8_t error_x = 0;
        std::int8_t error_y = 0;
        // The waypoint walked to, kept until reached so as not to waver.
        std::optional<sim::Vec2> waypoint{};
        // For the runner: where it stood last tick, and its way.
        sim::Vec2 previous{};
        bool going_up = false;
    };

    sim::PlayerInput play(int player, const sim::State& seen);

    util::Random random_;
    std::array<Mind, sim::kPlayerCount> minds_;
};

// The aim from one point towards another, its longer axis scaled to
// sim::kMaxAim, plus an error, clamped. (0, 0) if the points are the same.
[[nodiscard]] sim::PlayerInput aim_towards(sim::Vec2 from, sim::Vec2 to, int error_x = 0,
                                           int error_y = 0);

}  // namespace bots
