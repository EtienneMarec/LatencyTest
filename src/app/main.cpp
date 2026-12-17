#include <raylib.h>
#include <rlgl.h>

#include <cstring>

#include "sim/sim.hpp"

namespace {

constexpr int kWidth = 960;
constexpr int kHeight = 540;
constexpr int kSmokeFrames = 60;

void draw(const sim::State& state) {
    ClearBackground(RAYWHITE);
    // Placeholder positions until the simulation has some (step 1).
    DrawCircle(kWidth / 4, kHeight / 2, 20.0F, BLUE);
    DrawCircle(3 * kWidth / 4, kHeight / 2, 20.0F, RED);
    DrawText(TextFormat("tick %u", state.tick), 10, 10, 20, DARKGRAY);
}

}  // namespace

// Usage: latency_app [--smoke <image.png>]
// --smoke runs 60 ticks, saves the last frame, then exits.
int main(int argc, char** argv) {
    const bool smoke = argc == 3 && std::strcmp(argv[1], "--smoke") == 0;
    if (argc != 1 && !smoke) {
        TraceLog(LOG_ERROR, "usage: latency_app [--smoke <image.png>]");
        return 2;
    }

    InitWindow(kWidth, kHeight, "LatencyTest");
    if (!IsWindowReady()) {
        return 1;
    }
    SetTargetFPS(sim::kTicksPerSecond);

    // One tick per frame for now. Step 1 separates the two.
    sim::State state;
    bool ok = true;
    while (!WindowShouldClose()) {
        state = sim::step(state, sim::Inputs{});

        const bool last = smoke && state.tick == kSmokeFrames;

        BeginDrawing();
        draw(state);
        if (last) {
            // Read before EndDrawing: it swaps buffers, and reading after the
            // swap returned the previous frame.
            rlDrawRenderBatchActive();
            const Image frame = LoadImageFromScreen();
            ok = ExportImage(frame, argv[2]);
            UnloadImage(frame);
        }
        EndDrawing();

        if (last) {
            break;
        }
    }

    CloseWindow();
    return ok ? 0 : 1;
}
