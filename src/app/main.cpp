#include <raylib.h>
#include <rlgl.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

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
constexpr int kStatusHeight = 110;
constexpr int kWindowWidth = 2 * kViewWidth + kGap;
constexpr int kWindowHeight = kViewHeight + kStatusHeight;

constexpr const char* kPlayerNames[sim::kPlayerCount] = {"Blue", "Red"};
constexpr std::uint32_t kSmokeTicks = 240;
constexpr std::uint64_t kSmokeSeed = 2026;
constexpr std::uint32_t kFrameTicks = 600;  // 10 seconds of video.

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

// One of the two halves of the window: what one player sees in one game.
struct View {
    const methods::Session* game;
    int viewer;
    const char* method;  // Shown in the title in --compare, else nullptr.
};

const char* keys_text(sim::PlayerInput keys) {
    return TextFormat("keys: %s%s%s%s%s", (keys.buttons & sim::kUp) != 0 ? "up " : "",
                      (keys.buttons & sim::kDown) != 0 ? "down " : "",
                      (keys.buttons & sim::kLeft) != 0 ? "left " : "",
                      (keys.buttons & sim::kRight) != 0 ? "right " : "",
                      (keys.buttons & sim::kFire) != 0 ? "fire" : "");
}

// Draws what this player sees, plus hollow circles where the players really are
// (on the server, or with rollback, with every key taken so far): the gap
// between the two is the latency.
void draw_view(const View& view, int left, bool finished, sim::PlayerInput keys) {
    constexpr Color kColors[sim::kPlayerCount] = {BLUE, RED};
    const methods::Session& game = *view.game;
    const int viewer = view.viewer;
    const sim::State& seen = game.screen(viewer);
    const sim::State& real = game.true_state();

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
    if (view.method != nullptr) {
        DrawText(TextFormat("%s's screen, %s", kPlayerNames[viewer], view.method), 12, 10, 24,
                 kColors[viewer]);
    } else {
        DrawText(TextFormat("%s's screen", kPlayerNames[viewer]), 12, 10, 24, kColors[viewer]);
    }
    DrawText(keys_text(keys), 12, 40, 24, GRAY);
    DrawText(TextFormat("%d - %d", seen.players[0].score, seen.players[1].score),
             kArenaWidth / 2 - 30, 10, 30, DARKGRAY);
    // Ticks ahead of the real game (+) or behind it (-).
    const methods::Screen& screen = game.view(viewer);
    const auto from_real = [&](std::uint32_t tick) {
        return static_cast<long long>(tick) - static_cast<long long>(real.tick);
    };
    DrawText(TextFormat("ticks from the real game: you %+lld, opponent %+lld",
                        from_real(screen.state.tick), from_real(screen.opponent_tick)),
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

double mean_ms(const std::vector<int>& delays) {
    double total = 0.0;
    for (const int delay : delays) {
        total += milliseconds(delay);
    }
    return delays.empty() ? 0.0 : total / static_cast<double>(delays.size());
}

void draw(const std::array<View, 2>& views, const cli::Options& options, bool finished,
          const sim::Inputs& pressed) {
    ClearBackground(DARKGRAY);
    for (int side = 0; side < 2; ++side) {
        const View& view = views[side];
        const methods::Session& game = *view.game;
        const int viewer = view.viewer;
        const int left = side * (kViewWidth + kGap);
        draw_view(view, left, finished, pressed[viewer]);

        const int x = left + 10;
        // What this player sees: their own keys, and the opponent's.
        DrawText(TextFormat("key to screen, mean: yours %.0f ms, opponent's %.0f ms",
                            mean_ms(game.metrics(viewer).own_delays),
                            mean_ms(game.metrics(1 - viewer).opponent_delays)),
                 x, kViewHeight + 30, 20, RAYWHITE);
        const methods::PlayerMetrics& metrics = game.metrics(viewer);
        const methods::ClientMetrics& client = game.client_metrics(viewer);
        DrawText(TextFormat("corrections: %zu, rollbacks: %zu, jumps: yours %d, opponent's %d",
                            client.corrections.size(), client.rollbacks.size(), metrics.own_jumps,
                            metrics.opponent_jumps),
                 x, kViewHeight + 56, 20, LIGHTGRAY);
        const net::Stats& up = game.stats_to_server(viewer);
        const net::Stats& down = game.stats_to_client(viewer);
        DrawText(TextFormat("lost: %d of %d packets sent, %d of %d received", up.lost, up.sent,
                            down.lost, down.sent),
                 x, kViewHeight + 82, 20, LIGHTGRAY);
    }
    const net::Conditions& conditions = options.conditions;
    const methods::Settings& settings = options.settings;
    DrawText(TextFormat("round trip %.0f ms, jitter %.0f ms, loss %d%%, duplicates %d%%, "
                        "reordered %d%%, seed %llu, buffer %d, interp %d, delay %d",
                        static_cast<double>(conditions.latency.count()) * 2.0 / 1000.0,
                        static_cast<double>(conditions.jitter.count()) / 1000.0,
                        conditions.loss_percent, conditions.duplicate_percent,
                        conditions.reorder_percent,
                        static_cast<unsigned long long>(options.seed), settings.buffer_ticks,
                        settings.interpolation_ticks, settings.input_delay_ticks),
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
    const char* path = nullptr;    // Unused in kPlay.
    bool compare = false;          // Blue's screen with --left and with --method.
    methods::Method left = methods::Method::kNaive;
    const char* frames = nullptr;  // Directory for one image per tick, or nullptr.
    cli::Options network;
};

std::optional<Arguments> parse_arguments(std::span<const char* const> arguments) {
    Arguments result;
    while (!arguments.empty()) {
        const std::string_view name = arguments[0];
        if (name == "--compare") {
            result.compare = true;
            arguments = arguments.subspan(1);
            continue;
        }
        if (name == "--left") {
            if (arguments.size() < 2) {
                return std::nullopt;
            }
            const std::string_view method = arguments[1];
            if (method == "naive") {
                result.left = methods::Method::kNaive;
            } else if (method == "prediction") {
                result.left = methods::Method::kPrediction;
            } else if (method == "rollback") {
                result.left = methods::Method::kRollback;
            } else {
                return std::nullopt;
            }
            arguments = arguments.subspan(2);
            continue;
        }
        const bool takes_path = name == "--record" || name == "--replay" || name == "--smoke" ||
                                name == "--frames";
        if (!takes_path) {
            break;
        }
        if (arguments.size() < 2) {
            return std::nullopt;
        }
        if (name == "--frames") {
            result.frames = arguments[1];
        } else if (result.mode != Mode::kPlay) {
            return std::nullopt;  // One of record, replay and smoke at most.
        } else {
            result.mode = name == "--record" ? Mode::kRecord
                          : name == "--replay" ? Mode::kReplay
                                               : Mode::kSmoke;
            result.path = arguments[1];
        }
        arguments = arguments.subspan(2);
    }
    if (result.frames != nullptr && (result.mode == Mode::kRecord || result.mode == Mode::kSmoke)) {
        return std::nullopt;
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
                     "usage: latency_app [--record <file> | --replay <file> | --smoke <image.png>]\n"
                     "                   [--compare [--left <method>]] [--frames <directory>]\n"
                     "                   [options]\n"
                     "  --compare  Blue's screen with the --left method (naive), and with --method\n"
                     "  --frames   plays %u ticks, saving one image per tick\n%s",
                     kFrameTicks,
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

    // In --compare, both games get the same keys and the same network seed.
    // Between two server methods, packet N is lost in one if and only if it is
    // lost in the other; rollback has one link instead of two, so its luck
    // differs.
    std::vector<std::unique_ptr<methods::Session>> games;
    const cli::Options& options = arguments->network;
    const auto add_game = [&](methods::Method method) {
        methods::Settings settings = options.settings;
        settings.method = method;
        games.push_back(std::make_unique<methods::Session>(options.conditions, options.seed, settings));
    };
    std::array<View, 2> views{};
    if (arguments->compare) {
        add_game(arguments->left);
        add_game(options.settings.method);
        views = {View{games[0].get(), 0, methods::name(arguments->left)},
                 View{games[1].get(), 0, methods::name(options.settings.method)}};
    } else {
        add_game(options.settings.method);
        views = {View{games[0].get(), 0, nullptr}, View{games[0].get(), 1, nullptr}};
    }
    const methods::Session& game = *games[0];
    const bool frames = arguments->frames != nullptr;
    const auto finished = [&] {
        if (mode == Mode::kSmoke) {
            return game.elapsed_ticks() >= kSmokeTicks;
        }
        if (frames) {
            return game.elapsed_ticks() >= kFrameTicks;
        }
        return sim::match_over(game.true_state());
    };

    // A recording holds the keys the players pressed, tick by tick, and the
    // states of the same game without a network, so that replay_tool can check
    // it. Replaying presses the same keys at the same times, through the
    // network: the result differs from the recording as soon as there is delay.
    bots::RandomInputs bots(kSmokeSeed);
    sim::State without_network = sim::initial_state();
    const auto pressed_keys = [&]() -> sim::Inputs {
        if (mode == Mode::kReplay) {
            return game.elapsed_ticks() < recording.inputs.size()
                       ? recording.inputs[game.elapsed_ticks()]
                       : sim::Inputs{};
        }
        if (mode == Mode::kSmoke || frames) {
            return bots.next();
        }
        if (arguments->compare) {
            // Only Blue's screen is shown: Red is a bot.
            return {read_keyboard(kKeys[0]), bots.next()[1]};
        }
        return {read_keyboard(kKeys[0]), read_keyboard(kKeys[1])};
    };
    // When saving frames, time is one tick per frame, however long a frame
    // takes to save.
    const bool fixed_steps = mode == Mode::kSmoke || frames;
    app::TickClock clock;
    bool ok = true;
    sim::Inputs pressed{};
    std::uint32_t frame = 0;
    auto previous = std::chrono::steady_clock::now();
    while (!WindowShouldClose()) {
        const auto now = std::chrono::steady_clock::now();
        int ticks = clock.advance(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count());
        previous = now;
        if (frames) {
            ticks = 1;
        }

        for (int i = 0; i < ticks && !(fixed_steps && finished()); ++i) {
            // After the end, time goes on so that both screens catch up.
            pressed = pressed_keys();
            if (mode == Mode::kRecord && !sim::match_over(without_network)) {
                without_network = sim::step(without_network, pressed);
                recording.add(pressed, without_network);
            }
            for (const auto& each : games) {
                each->tick(pressed);
            }
        }

        const bool last = fixed_steps && finished();
        BeginDrawing();
        draw(views, options, finished(), pressed);
        if (frames && frame < game.elapsed_ticks()) {
            frame = game.elapsed_ticks();
            ok = ok && save_frame(TextFormat("%s/frame_%05u.png", arguments->frames, frame));
        }
        if (mode == Mode::kSmoke && last) {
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
