#include "app/view.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

namespace {

// The only place where the simulation's integers become floating point.
float pixels(std::int32_t units) {
    return static_cast<float>(units) / static_cast<float>(sim::kUnitsPerPixel);
}

Vector2 pixels(sim::Vec2 v) {
    return {pixels(v.x), pixels(v.y)};
}

float zoom() { return static_cast<float>(kViewWidth) / static_cast<float>(kArenaWidth); }

// How far along `direction` from `from` the ray leaves the box, or enters it
// if it starts outside: the smallest positive t, or infinity.
float enter_box(Vector2 from, Vector2 direction, float left, float top, float right, float bottom) {
    const auto slab = [](float start, float d, float low, float high, float& near, float& far) {
        if (d == 0.0F) {
            if (start < low || start > high) {
                near = std::numeric_limits<float>::infinity();
            }
            return;
        }
        float t1 = (low - start) / d;
        float t2 = (high - start) / d;
        if (t1 > t2) {
            std::swap(t1, t2);
        }
        near = std::max(near, t1);
        far = std::min(far, t2);
    };
    float near = -std::numeric_limits<float>::infinity();
    float far = std::numeric_limits<float>::infinity();
    slab(from.x, direction.x, left, right, near, far);
    slab(from.y, direction.y, top, bottom, near, far);
    return near <= far && near > 0.0F ? near : std::numeric_limits<float>::infinity();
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
                 .zoom = zoom()});
    DrawRectangle(0, 0, kArenaWidth, kArenaHeight, RAYWHITE);
}

void end_view() {
    EndMode2D();
    EndScissorMode();
}

void draw_state(const sim::State& seen, const sim::State* real) {
    for (const sim::Rect& wall : sim::walls(seen.rules.arena)) {
        DrawRectangleRec({pixels(wall.left), pixels(wall.top), pixels(wall.right - wall.left),
                          pixels(wall.bottom - wall.top)},
                         DARKGRAY);
    }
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

void draw_tracer(const sim::Shot& shot, int shooter, sim::Arena arena, float fade) {
    if (!shot.fired) {
        return;
    }
    const Vector2 from = pixels(shot.from);
    const float length = std::hypot(static_cast<float>(shot.aim.x), static_cast<float>(shot.aim.y));
    const Vector2 direction{static_cast<float>(shot.aim.x) / length,
                            static_cast<float>(shot.aim.y) / length};
    // Leaving the arena: the far side of the box it starts in.
    float end = std::numeric_limits<float>::infinity();
    const float sides[] = {(0.0F - from.x) / direction.x,
                           (static_cast<float>(kArenaWidth) - from.x) / direction.x,
                           (0.0F - from.y) / direction.y,
                           (static_cast<float>(kArenaHeight) - from.y) / direction.y};
    for (const float t : sides) {
        if (t > 0.0F && std::isfinite(t)) {
            end = std::min(end, t);
        }
    }
    for (const sim::Rect& wall : sim::walls(arena)) {
        end = std::min(end, enter_box(from, direction, pixels(wall.left), pixels(wall.top),
                                      pixels(wall.right), pixels(wall.bottom)));
    }
    const Color color = shot.hit ? GREEN : kPlayerColors[shooter];
    DrawLineEx(from, {from.x + direction.x * end, from.y + direction.y * end}, 3.0F,
               Fade(color, std::clamp(fade, 0.0F, 1.0F)));
}

void Tracers::remember(const sim::State& seen) {
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        if (seen.shots[i].fired) {
            shots_[i] = seen.shots[i];
            ticks_[i] = seen.tick;
        }
    }
}

void Tracers::draw(const sim::State& seen) const {
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        // A screen can go back in time (a new round with rollback): forget.
        if (!shots_[i].fired || seen.tick < ticks_[i] || seen.tick - ticks_[i] >= kTicks) {
            continue;
        }
        const float age = static_cast<float>(seen.tick - ticks_[i]) / static_cast<float>(kTicks);
        draw_tracer(shots_[i], i, seen.rules.arena, 1.0F - age);
    }
}

sim::PlayerInput with_mouse_aim(sim::PlayerInput keys, sim::Vec2 own, int left) {
    const Vector2 mouse = GetMousePosition();
    const Vector2 at{(mouse.x - static_cast<float>(left)) / zoom(), mouse.y / zoom()};
    const Vector2 circle = pixels(own);
    const float dx = at.x - circle.x;
    const float dy = at.y - circle.y;
    const float longest = std::max(std::abs(dx), std::abs(dy));
    if (longest >= 1.0F) {
        const float scale = static_cast<float>(sim::kMaxAim) / longest;
        keys.aim_x = static_cast<std::int8_t>(std::lround(dx * scale));
        keys.aim_y = static_cast<std::int8_t>(std::lround(dy * scale));
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        keys.buttons |= sim::kFire;
    }
    return keys;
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
