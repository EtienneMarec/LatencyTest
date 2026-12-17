#include <raylib.h>
#include <rlgl.h>

#include <chrono>
#include <cstring>
#include <optional>

#include "app/tick_clock.hpp"
#include "bots/random_inputs.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"

namespace {

constexpr int kWidth = sim::kArenaWidth / sim::kUnitsPerPixel;
constexpr int kHeight = sim::kArenaHeight / sim::kUnitsPerPixel;
constexpr std::uint32_t kSmokeTicks = 240;
constexpr std::uint64_t kSmokeSeed = 2026;

enum class Mode { kPlay, kRecord, kReplay, kSmoke };

struct Keys {
    int up, down, left, right, fire;
};

// raylib names keys by position on a US keyboard: W A S D is Z Q S D on AZERTY.
constexpr Keys kKeys[sim::kPlayerCount] = {
    {KEY_W, KEY_S, KEY_A, KEY_D, KEY_SPACE},
    {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER},
};

sim::PlayerInput read_keyboard(const Keys& keys) {
    int buttons = 0;
    buttons |= IsKeyDown(keys.up) ? sim::kUp : 0;
    buttons |= IsKeyDown(keys.down) ? sim::kDown : 0;
    buttons |= IsKeyDown(keys.left) ? sim::kLeft : 0;
    buttons |= IsKeyDown(keys.right) ? sim::kRight : 0;
    buttons |= IsKeyDown(keys.fire) ? sim::kFire : 0;
    return {static_cast<std::uint8_t>(buttons)};
}

// The only place where the simulation's integers become floating point.
float pixels(std::int32_t units) {
    return static_cast<float>(units) / static_cast<float>(sim::kUnitsPerPixel);
}

Vector2 pixels(sim::Vec2 v) {
    return {pixels(v.x), pixels(v.y)};
}

void draw(const sim::State& state, bool finished) {
    constexpr Color kColors[sim::kPlayerCount] = {BLUE, RED};

    ClearBackground(RAYWHITE);
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        const sim::Player& player = state.players[i];
        const Vector2 center = pixels(player.position);
        const Vector2 aim = {center.x + 24.0F * static_cast<float>(player.facing.x),
                             center.y + 24.0F * static_cast<float>(player.facing.y)};
        DrawLineEx(center, aim, 4.0F, kColors[i]);
        DrawCircleV(center, pixels(sim::kPlayerRadius), kColors[i]);
        for (const sim::Bullet& bullet : state.bullets[i]) {
            if (bullet.active) {
                DrawCircleV(pixels(bullet.position), pixels(sim::kBulletRadius), kColors[i]);
            }
        }
    }
    DrawText(TextFormat("%d - %d", state.players[0].score, state.players[1].score),
             kWidth / 2 - 30, 10, 30, DARKGRAY);
    DrawText(TextFormat("tick %u", state.tick), 10, 10, 20, GRAY);
    if (finished) {
        DrawText("end", kWidth / 2 - 20, kHeight / 2, 30, DARKGRAY);
    }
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

std::optional<Mode> parse_mode(int argc, char** argv) {
    if (argc == 1) {
        return Mode::kPlay;
    }
    if (argc == 3 && std::strcmp(argv[1], "--record") == 0) {
        return Mode::kRecord;
    }
    if (argc == 3 && std::strcmp(argv[1], "--replay") == 0) {
        return Mode::kReplay;
    }
    if (argc == 3 && std::strcmp(argv[1], "--smoke") == 0) {
        return Mode::kSmoke;
    }
    return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
    const std::optional<Mode> mode = parse_mode(argc, argv);
    if (!mode) {
        TraceLog(LOG_ERROR,
                 "usage: latency_app [--record <file> | --replay <file> | --smoke <image.png>]");
        return 2;
    }

    replay::Recording recording;
    if (mode == Mode::kReplay) {
        std::optional<replay::Recording> loaded = replay::load(argv[2]);
        if (!loaded) {
            TraceLog(LOG_ERROR, "%s is not a recording", argv[2]);
            return 2;
        }
        recording = *std::move(loaded);
    }

    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(kWidth, kHeight, "LatencyTest");
    if (!IsWindowReady()) {
        return 1;
    }

    const auto finished = [&](const sim::State& state) {
        switch (*mode) {
            case Mode::kReplay:
                return state.tick >= recording.inputs.size();
            case Mode::kSmoke:
                return state.tick >= kSmokeTicks;
            default:
                return sim::match_over(state);
        }
    };

    bots::RandomInputs bots(kSmokeSeed);
    const auto next_inputs = [&](const sim::State& state) -> sim::Inputs {
        switch (*mode) {
            case Mode::kReplay:
                return recording.inputs[state.tick];
            case Mode::kSmoke:
                return bots.next();
            default:
                return {read_keyboard(kKeys[0]), read_keyboard(kKeys[1])};
        }
    };

    sim::State state = sim::initial_state();
    app::TickClock clock;
    bool ok = true;
    auto previous = std::chrono::steady_clock::now();
    while (!WindowShouldClose()) {
        const auto now = std::chrono::steady_clock::now();
        const int ticks = clock.advance(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count());
        previous = now;

        for (int i = 0; i < ticks && !finished(state); ++i) {
            const sim::Inputs inputs = next_inputs(state);
            state = sim::step(state, inputs);
            if (mode == Mode::kRecord) {
                recording.add(inputs, state);
            }
        }

        const bool last = mode == Mode::kSmoke && finished(state);
        BeginDrawing();
        draw(state, finished(state));
        if (last) {
            ok = save_frame(argv[2]);
        }
        EndDrawing();
        if (last) {
            break;
        }
    }
    CloseWindow();

    if (mode == Mode::kRecord) {
        ok = replay::save(recording, argv[2]);
    }
    return ok ? 0 : 1;
}
