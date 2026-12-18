#pragma once

#include <raylib.h>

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

// The players and bullets of `seen`, and hollow circles where the players
// really are, if `real` is given.
void draw_state(const sim::State& seen, const sim::State* real);
// The view's title, the keys held and the score, at the top.
void draw_header(const char* title, int viewer, sim::PlayerInput keys, const sim::State& seen);

// Saves what has been drawn so far. Call it before EndDrawing.
bool save_frame(const char* path);

}  // namespace app
