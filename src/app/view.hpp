#pragma once

#include <raylib.h>

#include <array>
#include <cstdint>

#include "sim/sim.hpp"

// Drawing shared by the window's modes. raylib only, no game logic.
namespace app {

inline constexpr int kArenaWidth = sim::kArenaWidth / sim::kUnitsPerPixel;
inline constexpr int kArenaHeight = sim::kArenaHeight / sim::kUnitsPerPixel;

// Split screen: each player's view is the arena at two thirds of its size.
inline constexpr int kViewWidth = kArenaWidth * 2 / 3;
inline constexpr int kViewHeight = kArenaHeight * 2 / 3;
inline constexpr int kGap = 4;
inline constexpr int kStatusHeight = 110;

inline constexpr const char* kPlayerNames[sim::kPlayerCount] = {"Blue", "Red"};
inline constexpr Color kPlayerColors[sim::kPlayerCount] = {BLUE, RED};

struct Keys {
    int up, down, left, right, fire;
};

// raylib names keys by position on a US keyboard: W A S D is Z Q S D on AZERTY.
inline constexpr Keys kKeys[sim::kPlayerCount] = {
    {KEY_W, KEY_S, KEY_A, KEY_D, KEY_SPACE},
    {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER},
};

[[nodiscard]] sim::PlayerInput read_keyboard(const Keys& keys);
[[nodiscard]] const char* keys_text(sim::PlayerInput keys);

// Between these two calls, drawing is in arena pixels, clipped to the view
// that starts `left` pixels from the window's left edge.
void begin_view(int left);
void end_view();

// The walls, players, bullets and shots of `seen`, and hollow circles where
// the players really are, if `real` is given.
void draw_state(const sim::State& seen, const sim::State* real);

// The tracer of an instant shot, from the shooter to the first wall or edge
// it meets: green if it hit, else the shooter's colour. `fade` goes from 1
// (just fired) to 0.
void draw_tracer(const sim::Shot& shot, int shooter, sim::Arena arena, float fade);

// A shot lasts one tick in the game: this keeps each player's last one on one
// screen for a few ticks, so that it can be seen.
class Tracers {
public:
    // Call after each tick with what the screen shows.
    void remember(const sim::State& seen);
    // Call between begin_view and end_view.
    void draw(const sim::State& seen) const;

private:
    static constexpr std::uint32_t kTicks = 15;  // A quarter of a second.
    std::array<sim::Shot, sim::kPlayerCount> shots_{};
    std::array<std::uint32_t, sim::kPlayerCount> ticks_{};
};

// The keys, with the aim pointing from `own` (the player's circle as their
// view shows it) to the mouse, in the view starting `left` pixels from the
// window's left edge. The left mouse button fires too.
[[nodiscard]] sim::PlayerInput with_mouse_aim(sim::PlayerInput keys, sim::Vec2 own, int left);

// The view's title, the keys held and the score, at the top.
void draw_header(const char* title, int viewer, sim::PlayerInput keys, const sim::State& seen);

// Saves what has been drawn so far. Call it before EndDrawing.
bool save_frame(const char* path);

}  // namespace app
