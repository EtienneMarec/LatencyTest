#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>

namespace sim {

// --- Rules -------------------------------------------------------------------
// Positions are integers counted in 1/256 of a pixel ("units"): fine enough for
// smooth movement, and exact on every machine, unlike floating point.

inline constexpr int kTicksPerSecond = 60;
inline constexpr std::uint32_t kMatchTicks = 60 * kTicksPerSecond;
inline constexpr int kPlayerCount = 2;

inline constexpr std::int32_t kUnitsPerPixel = 256;
inline constexpr std::int32_t kArenaWidth = 960 * kUnitsPerPixel;
inline constexpr std::int32_t kArenaHeight = 540 * kUnitsPerPixel;

inline constexpr std::int32_t kPlayerRadius = 16 * kUnitsPerPixel;
inline constexpr std::int32_t kBulletRadius = 5 * kUnitsPerPixel;

// Speeds are per tick. The diagonal value is the speed on each axis,
// speed / sqrt(2), so that diagonals are not faster.
inline constexpr std::int32_t kPlayerSpeed = 4 * kUnitsPerPixel;
inline constexpr std::int32_t kPlayerSpeedDiagonal = 724;
inline constexpr std::int32_t kBulletSpeed = 8 * kUnitsPerPixel;
inline constexpr std::int32_t kBulletSpeedDiagonal = 1448;

inline constexpr std::uint8_t kFireCooldownTicks = 20;

// Instant shots only: each round starts with both players frozen for
// kFreezeTicks, then free to move but not to fire for one more cooldown. Without
// it, a fire button held on the opponent's spawn scored on every tick.
inline constexpr std::uint8_t kFreezeTicks = 20;
// The cooldown a round starts with, under instant shots. A player whose
// cooldown is above kFireCooldownTicks is frozen; a shot never sets it that
// high, so only a round start does.
inline constexpr std::uint8_t kRoundStartCooldown = kFreezeTicks + kFireCooldownTicks + 1;

// A bullet crosses the arena in 120 ticks at most, so a player firing every
// 20 ticks never has more than 7 in flight.
inline constexpr int kMaxBulletsPerPlayer = 8;

// --- Rules of a match ---------------------------------------------------------
// Chosen before the match and the same on every machine. The defaults are the
// game of steps 0 to 7.

enum class Weapon : std::uint8_t {
    kBullets,  // Slow bullets that can be dodged.
    kHitscan,  // An instant shot along the aim.
};

enum class Arena : std::uint8_t {
    kOpen,      // No walls.
    kWalls,     // Pillars to hide behind, for full matches.
    kPeek,      // One corner: a player holds it, the other walks out.
    kCrossing,  // Two covers: a player runs across the open lane between them.
};

inline constexpr int kWeaponCount = 2;
inline constexpr int kArenaCount = 4;

struct Rules {
    Weapon weapon = Weapon::kBullets;
    Arena arena = Arena::kOpen;

    bool operator==(const Rules&) const = default;
};

// --- Inputs ------------------------------------------------------------------

enum Button : std::uint8_t {
    kUp = 1 << 0,
    kDown = 1 << 1,
    kLeft = 1 << 2,
    kRight = 1 << 3,
    kFire = 1 << 4,
};

// The longest aim on each axis. -128 is not used, so that every aim has a
// mirror image.
inline constexpr int kMaxAim = 127;

// Buttons held by one player during one tick, one bit per button, and where
// the player aims: a direction, not a point, each axis from -kMaxAim to
// kMaxAim. (0, 0) means "the way I face". Only the instant shot uses the aim;
// slow bullets fly the way the player faces.
struct PlayerInput {
    std::uint8_t buttons = 0;
    std::int8_t aim_x = 0;
    std::int8_t aim_y = 0;

    bool operator==(const PlayerInput&) const = default;
};

using Inputs = std::array<PlayerInput, kPlayerCount>;

// --- State -------------------------------------------------------------------

struct Vec2 {
    std::int32_t x = 0;
    std::int32_t y = 0;

    bool operator==(const Vec2&) const = default;
};

struct Player {
    Vec2 position;
    Vec2 facing;  // Each axis is -1, 0 or 1. Never (0, 0) during a match.
    std::uint8_t cooldown = 0;  // Ticks left before the next shot (and see kFreezeTicks).
    std::uint16_t score = 0;

    bool operator==(const Player&) const = default;
};

// A free slot is always exactly Bullet{}, so that equal games are equal states.
struct Bullet {
    Vec2 position;
    Vec2 velocity;
    bool active = false;

    bool operator==(const Bullet&) const = default;
};

using Bullets = std::array<Bullet, kMaxBulletsPerPlayer>;

// An instant shot fired during the last tick, kept for one tick so that
// screens can draw it and measures can read it. Always Shot{} with slow
// bullets, and when the player did not fire.
struct Shot {
    bool fired = false;
    Vec2 from;  // The shooter's position.
    Vec2 aim;   // Each axis from -kMaxAim to kMaxAim, never (0, 0) when fired.
    bool hit = false;

    bool operator==(const Shot&) const = default;
};

// Everything the game needs to compute the next tick, and nothing else.
// When adding a field, hash_state() stops compiling until it is hashed too.
struct State {
    Rules rules{};
    std::uint32_t tick = 0;
    std::uint16_t round = 0;  // Rounds finished so far: each hit, or trade, ends one.
    std::array<Player, kPlayerCount> players;
    std::array<Bullets, kPlayerCount> bullets;  // Indexed by shooter.
    std::array<Shot, kPlayerCount> shots;       // Indexed by shooter.

    bool operator==(const State&) const = default;
};

// Rollback will copy states many times per frame: no pointers, no allocation.
static_assert(std::is_trivially_copyable_v<State>);

// --- Arenas ------------------------------------------------------------------

// An axis-aligned wall, in units: left <= x <= right, top <= y <= bottom.
struct Rect {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
};

// The walls of an arena. Players cannot enter them, slow bullets stop at them
// and the instant shot does not go through them.
[[nodiscard]] std::span<const Rect> walls(Arena arena);

// Whether a circle overlaps a wall (touching is not overlapping).
[[nodiscard]] bool overlaps_wall(Vec2 center, std::int32_t radius, Arena arena);

// In kPeek and kCrossing the players have different roles: one moves (peeks
// out, or runs across), the other holds still and waits. They swap every
// round, so that each seat plays each role half the time. In kOpen and kWalls
// both play the same part and this is always player 0.
[[nodiscard]] int mover(Arena arena, std::uint16_t round);

// --- Instant shot ------------------------------------------------------------

// Whether the segment from a to b is clear of walls (touching one blocks it).
[[nodiscard]] bool clear_line(Vec2 a, Vec2 b, Arena arena);

// Whether a whole player circle at `circle` is hidden from `from` by walls:
// the line to its centre is blocked, and so are the lines to its two sides
// across that line, one radius away (rounded to the nearest unit). A corner
// can still cut between the three lines.
[[nodiscard]] bool hidden(Vec2 from, Vec2 circle, Arena arena);

// Whether an instant shot from `from` along `aim` hits a player at `target`:
// the ray passes within kPlayerRadius of the target, and no wall blocks the
// segment from the shooter to the point of the ray closest to the target.
// Integers only, the same on every machine.
[[nodiscard]] bool ray_hits(Vec2 from, Vec2 aim, Vec2 target, Arena arena);

// Where the instant shots of one tick look for their target. target[i] is
// where player i's shot looks for the opponent; empty: where the opponent is
// at the start of the tick, as in a local game. A server that compensates
// for latency fills it with where the shooter saw the opponent.
// miss[i]: player i's shot leaves but cannot hit, as a server that refused
// the shooter's claim decides.
struct HitContext {
    std::array<std::optional<Vec2>, kPlayerCount> target;
    std::array<bool, kPlayerCount> miss{};
};

// The direction an instant shot of this input takes: its aim, or the facing
// if it has none.
[[nodiscard]] Vec2 aim_of(const Player& player, PlayerInput input);

// --- Functions ---------------------------------------------------------------

// The state at the start of a round: each hit, or trade, starts the next one.
// Scores and tick are left at zero for the caller to fill in.
[[nodiscard]] State start_round(Rules rules, std::uint16_t round);

// The state of a new match: the start of round 0.
[[nodiscard]] State initial_state(Rules rules = {});

// Returns the state one tick later. Same arguments, same result, always.
// Keeps simulating past the end of the match: stopping is up to the caller.
[[nodiscard]] State step(const State& state, const Inputs& inputs);
[[nodiscard]] State step(const State& state, const Inputs& inputs, const HitContext& context);

[[nodiscard]] constexpr bool match_over(const State& state) {
    return state.tick >= kMatchTicks;
}

// Fingerprint of the whole state: equal states give equal hashes.
[[nodiscard]] std::uint64_t hash_state(const State& state);

}  // namespace sim
