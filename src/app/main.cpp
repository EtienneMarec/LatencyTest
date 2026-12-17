#include <raylib.h>
#include <rlgl.h>

#include <chrono>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "app/tick_clock.hpp"
#include "bots/random_inputs.hpp"
#include "cli/network_options.hpp"
#include "methods/state_broadcast.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"

namespace {

constexpr int kArenaWidth = sim::kArenaWidth / sim::kUnitsPerPixel;
constexpr int kArenaHeight = sim::kArenaHeight / sim::kUnitsPerPixel;

// Split screen: each player's view is the arena at two thirds of its size.
constexpr int kViewWidth = kArenaWidth * 2 / 3;
constexpr int kViewHeight = kArenaHeight * 2 / 3;
constexpr int kGap = 4;
constexpr int kStatusHeight = 56;
constexpr int kWindowWidth = 2 * kViewWidth + kGap;
constexpr int kWindowHeight = kViewHeight + kStatusHeight;

constexpr const char* kPlayerNames[sim::kPlayerCount] = {"Blue", "Red"};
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

// Draws what this player sees, plus hollow circles where the players really are
// on the server: the gap between the two is the latency.
void draw_view(const methods::StateBroadcast& game, int viewer, bool finished) {
    constexpr Color kColors[sim::kPlayerCount] = {BLUE, RED};
    const sim::State& seen = game.view(viewer).state();
    const sim::State& real = game.server_state();

    const int left = viewer * (kViewWidth + kGap);
    BeginScissorMode(left, 0, kViewWidth, kViewHeight);
    BeginMode2D({.offset = {static_cast<float>(left), 0.0F},
                 .target = {0.0F, 0.0F},
                 .rotation = 0.0F,
                 .zoom = static_cast<float>(kViewWidth) / static_cast<float>(kArenaWidth)});
    DrawRectangle(0, 0, kArenaWidth, kArenaHeight, RAYWHITE);
    for (int i = 0; i < sim::kPlayerCount; ++i) {
        const sim::Player& player = seen.players[i];
        const Vector2 center = pixels(player.position);
        const Vector2 aim = {center.x + 24.0F * static_cast<float>(player.facing.x),
                             center.y + 24.0F * static_cast<float>(player.facing.y)};
        DrawLineEx(center, aim, 4.0F, kColors[i]);
        DrawCircleV(center, pixels(sim::kPlayerRadius), kColors[i]);
        for (const sim::Bullet& bullet : seen.bullets[i]) {
            if (bullet.active) {
                DrawCircleV(pixels(bullet.position), pixels(sim::kBulletRadius), kColors[i]);
            }
        }
        const Vector2 real_center = pixels(real.players[i].position);
        DrawCircleLinesV(real_center, pixels(sim::kPlayerRadius), GRAY);
    }
    DrawText(TextFormat("%s's screen", kPlayerNames[viewer]), 12, 10, 24, kColors[viewer]);
    DrawText(TextFormat("%d - %d", seen.players[0].score, seen.players[1].score),
             kArenaWidth / 2 - 30, 10, 30, DARKGRAY);
    DrawText(TextFormat("tick %u, %u behind", seen.tick, real.tick - seen.tick), 12,
             kArenaHeight - 32, 24, GRAY);
    if (finished) {
        DrawText("end", kArenaWidth / 2 - 20, kArenaHeight / 2, 30, DARKGRAY);
    }
    EndMode2D();
    EndScissorMode();
}

void draw(const methods::StateBroadcast& game, const cli::NetworkOptions& options, bool finished) {
    ClearBackground(DARKGRAY);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        draw_view(game, player, finished);
        const net::Stats& stats = game.stats(player);
        DrawText(TextFormat("server to %s: %d sent, %d lost, %d twice, %d late",
                            kPlayerNames[player], stats.sent, stats.lost, stats.duplicated,
                            stats.held_back),
                 player * (kViewWidth + kGap) + 10, kViewHeight + 30, 20, LIGHTGRAY);
    }
    const net::Conditions& conditions = options.conditions;
    DrawText(TextFormat("round trip %.0f ms, jitter %.0f ms, loss %d%%, duplicates %d%%, "
                        "reordered %d%%, seed %llu",
                        static_cast<double>(conditions.latency.count()) * 2.0 / 1000.0,
                        static_cast<double>(conditions.jitter.count()) / 1000.0,
                        conditions.loss_percent, conditions.duplicate_percent,
                        conditions.reorder_percent,
                        static_cast<unsigned long long>(options.seed)),
             10, kViewHeight + 6, 20, RAYWHITE);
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

struct Arguments {
    Mode mode = Mode::kPlay;
    const char* path = nullptr;  // Unused in kPlay.
    cli::NetworkOptions network;
};

std::optional<Arguments> parse_arguments(std::span<const char* const> arguments) {
    Arguments result;
    if (arguments.size() >= 2) {
        const std::string_view name = arguments[0];
        if (name == "--record") {
            result.mode = Mode::kRecord;
        } else if (name == "--replay") {
            result.mode = Mode::kReplay;
        } else if (name == "--smoke") {
            result.mode = Mode::kSmoke;
        }
        if (result.mode != Mode::kPlay) {
            result.path = arguments[1];
            arguments = arguments.subspan(2);
        }
    }
    const auto network = cli::parse_network_options(arguments);
    if (!network) {
        return std::nullopt;
    }
    result.network = *network;
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<const char* const> all(argv, static_cast<std::size_t>(argc));
    const std::optional<Arguments> arguments = parse_arguments(all.subspan(1));
    if (!arguments) {
        std::fprintf(stderr,
                     "usage: latency_app [--record <file> | --replay <file> | --smoke <image.png>] "
                     "[network options]\n%s",
                     cli::kNetworkUsage);
        return 2;
    }
    const Mode mode = arguments->mode;

    replay::Recording recording;
    if (mode == Mode::kReplay) {
        std::optional<replay::Recording> loaded = replay::load(arguments->path);
        if (!loaded) {
            TraceLog(LOG_ERROR, "%s is not a recording", arguments->path);
            return 2;
        }
        recording = *std::move(loaded);
    }

    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(kWindowWidth, kWindowHeight, "LatencyTest");
    if (!IsWindowReady()) {
        return 1;
    }

    const auto finished = [&](const sim::State& state) {
        switch (mode) {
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
        switch (mode) {
            case Mode::kReplay:
                return recording.inputs[state.tick];
            case Mode::kSmoke:
                return bots.next();
            default:
                return {read_keyboard(kKeys[0]), read_keyboard(kKeys[1])};
        }
    };

    methods::StateBroadcast game(arguments->network.conditions, arguments->network.seed);
    app::TickClock clock;
    bool ok = true;
    auto previous = std::chrono::steady_clock::now();
    while (!WindowShouldClose()) {
        const auto now = std::chrono::steady_clock::now();
        const int ticks = clock.advance(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count());
        previous = now;

        for (int i = 0; i < ticks; ++i) {
            if (!finished(game.server_state())) {
                const sim::Inputs inputs = next_inputs(game.server_state());
                game.tick(inputs);
                if (mode == Mode::kRecord) {
                    recording.add(inputs, game.server_state());
                }
            } else if (mode != Mode::kSmoke) {
                game.idle_tick();  // Let both screens catch up.
            }
        }

        const bool last = mode == Mode::kSmoke && finished(game.server_state());
        BeginDrawing();
        draw(game, arguments->network, finished(game.server_state()));
        if (last) {
            ok = save_frame(arguments->path);
        }
        EndDrawing();
        if (last) {
            break;
        }
    }
    CloseWindow();

    if (mode == Mode::kRecord) {
        ok = replay::save(recording, arguments->path);
    }
    return ok ? 0 : 1;
}
