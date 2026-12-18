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
#include "cli/options.hpp"
#include "methods/session.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"

namespace {

constexpr int kArenaWidth = sim::kArenaWidth / sim::kUnitsPerPixel;
constexpr int kArenaHeight = sim::kArenaHeight / sim::kUnitsPerPixel;

// Split screen: each player's view is the arena at two thirds of its size.
constexpr int kViewWidth = kArenaWidth * 2 / 3;
constexpr int kViewHeight = kArenaHeight * 2 / 3;
constexpr int kGap = 4;
constexpr int kStatusHeight = 84;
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
void draw_view(const methods::Session& game, int viewer, bool finished) {
    constexpr Color kColors[sim::kPlayerCount] = {BLUE, RED};
    const sim::State& seen = game.screen(viewer);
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
    // Ticks ahead of the server (+) or behind it (-).
    const methods::Screen& view = game.view(viewer);
    const auto from_server = [&](std::uint32_t tick) {
        return static_cast<long long>(tick) - static_cast<long long>(real.tick);
    };
    DrawText(TextFormat("ticks from the server: you %+lld, opponent %+lld",
                        from_server(view.state.tick), from_server(view.opponent_tick)),
             12, kArenaHeight - 32, 24, GRAY);
    if (finished) {
        DrawText("end", kArenaWidth / 2 - 20, kArenaHeight / 2, 30, DARKGRAY);
    }
    EndMode2D();
    EndScissorMode();
}

double milliseconds(int ticks) {
    return ticks * 1000.0 / sim::kTicksPerSecond;
}

// Delay between a key and the screen: the last one and the mean so far.
const char* delay_text(const methods::PlayerMetrics& metrics) {
    if (metrics.own_delays.empty()) {
        return "key to screen: nothing measured yet";
    }
    double total = 0.0;
    for (const int delay : metrics.own_delays) {
        total += milliseconds(delay);
    }
    return TextFormat("key to screen: last %.0f ms, mean %.0f ms over %zu changes",
                      milliseconds(metrics.own_delays.back()),
                      total / static_cast<double>(metrics.own_delays.size()),
                      metrics.own_delays.size());
}

void draw(const methods::Session& game, const cli::Options& options, bool finished) {
    ClearBackground(DARKGRAY);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        draw_view(game, player, finished);
        const int left = player * (kViewWidth + kGap) + 10;
        DrawText(delay_text(game.metrics(player)), left, kViewHeight + 30, 20, RAYWHITE);
        const net::Stats& up = game.stats_to_server(player);
        const net::Stats& down = game.stats_to_client(player);
        DrawText(TextFormat("lost: %d of %d keys sent, %d of %d states received", up.lost, up.sent,
                            down.lost, down.sent),
                 left, kViewHeight + 56, 20, LIGHTGRAY);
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
    cli::Options network;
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
    const auto network = cli::parse_options(arguments);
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
                     "[options]\n%s",
                     cli::kUsage);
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

    methods::Session game(arguments->network.conditions, arguments->network.seed,
                       arguments->network.settings);
    const auto finished = [&] {
        return mode == Mode::kSmoke ? game.elapsed_ticks() >= kSmokeTicks
                                    : sim::match_over(game.server_state());
    };

    // A recording holds the keys the players pressed, tick by tick, and the
    // states of the same game without a network, so that replay_tool can check
    // it. Replaying presses the same keys at the same times, through the
    // network: the result differs from the recording as soon as there is delay.
    bots::RandomInputs bots(kSmokeSeed);
    sim::State without_network = sim::initial_state();
    const auto pressed_keys = [&]() -> sim::Inputs {
        switch (mode) {
            case Mode::kReplay:
                return game.elapsed_ticks() < recording.inputs.size()
                           ? recording.inputs[game.elapsed_ticks()]
                           : sim::Inputs{};
            case Mode::kSmoke:
                return bots.next();
            default:
                return {read_keyboard(kKeys[0]), read_keyboard(kKeys[1])};
        }
    };
    app::TickClock clock;
    bool ok = true;
    auto previous = std::chrono::steady_clock::now();
    while (!WindowShouldClose()) {
        const auto now = std::chrono::steady_clock::now();
        const int ticks = clock.advance(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count());
        previous = now;

        for (int i = 0; i < ticks && !(mode == Mode::kSmoke && finished()); ++i) {
            // After the end, time goes on so that both screens catch up.
            const sim::Inputs pressed = pressed_keys();
            if (mode == Mode::kRecord && !sim::match_over(without_network)) {
                without_network = sim::step(without_network, pressed);
                recording.add(pressed, without_network);
            }
            game.tick(pressed);
        }

        const bool last = mode == Mode::kSmoke && finished();
        BeginDrawing();
        draw(game, arguments->network, finished());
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
