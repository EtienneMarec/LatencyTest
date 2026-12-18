#include "app/view.hpp"

#include <rlgl.h>

namespace app {

namespace {

// The only place where the simulation's integers become floating point.
float pixels(std::int32_t units) {
    return static_cast<float>(units) / static_cast<float>(sim::kUnitsPerPixel);
}

Vector2 pixels(sim::Vec2 v) {
    return {pixels(v.x), pixels(v.y)};
}

}  // namespace

sim::PlayerInput read_keyboard(const Keys& keys) {
    int buttons = 0;
    buttons |= IsKeyDown(keys.up) ? sim::kUp : 0;
    buttons |= IsKeyDown(keys.down) ? sim::kDown : 0;
    buttons |= IsKeyDown(keys.left) ? sim::kLeft : 0;
    buttons |= IsKeyDown(keys.right) ? sim::kRight : 0;
    buttons |= IsKeyDown(keys.fire) ? sim::kFire : 0;
    return {static_cast<std::uint8_t>(buttons)};
}

const char* keys_text(sim::PlayerInput keys) {
    return TextFormat("keys: %s%s%s%s%s", (keys.buttons & sim::kUp) != 0 ? "up " : "",
                      (keys.buttons & sim::kDown) != 0 ? "down " : "",
                      (keys.buttons & sim::kLeft) != 0 ? "left " : "",
                      (keys.buttons & sim::kRight) != 0 ? "right " : "",
                      (keys.buttons & sim::kFire) != 0 ? "fire" : "");
}

void begin_view(int left) {
    BeginScissorMode(left, 0, kViewWidth, kViewHeight);
    BeginMode2D({.offset = {static_cast<float>(left), 0.0F},
                 .target = {0.0F, 0.0F},
                 .rotation = 0.0F,
                 .zoom = static_cast<float>(kViewWidth) / static_cast<float>(kArenaWidth)});
    DrawRectangle(0, 0, kArenaWidth, kArenaHeight, RAYWHITE);
}

void end_view() {
    EndMode2D();
    EndScissorMode();
}

void draw_state(const sim::State& seen, const sim::State* real) {
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        const sim::Player& player = seen.players[i];
        const Vector2 center = pixels(player.position);
        const Vector2 aim = {center.x + 24.0F * static_cast<float>(player.facing.x),
                             center.y + 24.0F * static_cast<float>(player.facing.y)};
        DrawLineEx(center, aim, 4.0F, kPlayerColors[i]);
        DrawCircleV(center, pixels(sim::kPlayerRadius), kPlayerColors[i]);
        for (const sim::Bullet& bullet : seen.bullets[i]) {
            if (bullet.active) {
                DrawCircleV(pixels(bullet.position), pixels(sim::kBulletRadius), kPlayerColors[i]);
            }
        }
        if (real != nullptr) {
            DrawCircleLinesV(pixels(real->players[i].position), pixels(sim::kPlayerRadius), GRAY);
        }
    }
}

void draw_header(const char* title, int viewer, sim::PlayerInput keys, const sim::State& seen) {
    DrawText(title, 12, 10, 24, kPlayerColors[viewer]);
    DrawText(keys_text(keys), 12, 40, 24, GRAY);
    DrawText(TextFormat("%d - %d", seen.players[0].score, seen.players[1].score),
             kArenaWidth / 2 - 30, 10, 30, DARKGRAY);
}

bool save_frame(const char* path) {
    // Must run before EndDrawing: it swaps buffers, and reading after the swap
    // returns the previous frame.
    rlDrawRenderBatchActive();
    const Image frame = LoadImageFromScreen();
    const bool ok = ExportImage(frame, path);
    UnloadImage(frame);
    return ok;
}

}  // namespace app
