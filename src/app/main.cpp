#include <raylib.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "app/online.hpp"
#include "app/tick_clock.hpp"
#include "app/view.hpp"
#include "bots/random_inputs.hpp"
#include "cli/options.hpp"
#include "methods/session.hpp"
#include "replay/replay.hpp"
#include "sim/sim.hpp"

namespace {

using namespace app;

constexpr int kWindowWidth = 2 * kViewWidth + kGap;
constexpr int kWindowHeight = kViewHeight + kStatusHeight;

constexpr std::uint32_t kSmokeTicks = 240;
constexpr std::uint64_t kSmokeSeed = 2026;
constexpr std::uint32_t kFrameTicks = 600;  // 10 seconds of video.

enum class Mode { kPlay, kRecord, kReplay, kSmoke };

// One of the two halves of the window: what one player sees in one game.
struct View {
    const methods::Session* game;
    int viewer;
    const char* method;  // Shown in the title in --compare, else nullptr.
    Tracers tracers{};
};

// Draws what this player sees, plus hollow circles where the players really are
// (on the server, or with rollback, with every key taken so far): the gap
// between the two is the latency.
void draw_view(const View& view, int left, bool finished, sim::PlayerInput keys) {
    const methods::Session& game = *view.game;
    const int viewer = view.viewer;
    const sim::State& seen = game.screen(viewer);
    const sim::State& real = game.true_state();

    begin_view(left);
    draw_state(seen, &real);
    view.tracers.draw(seen);
    const char* title = view.method != nullptr
                            ? TextFormat("%s's screen, %s", kPlayerNames[viewer], view.method)
                            : TextFormat("%s's screen", kPlayerNames[viewer]);
    draw_header(title, viewer, keys, seen);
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
    end_view();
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
    const methods::Settings& settings = options.settings;
    const auto round_trip = [](const net::Conditions& c) {
        return static_cast<double>(c.latency.count()) * 2.0 / 1000.0;
    };
    if (cli::same_network(options)) {
        const net::Conditions& conditions = options.conditions[0];
        DrawText(TextFormat("round trip %.0f ms, jitter %.0f ms, loss %d%%, duplicates %d%%, "
                            "reordered %d%%, seed %llu, buffer %d, interp %d, delay %d",
                            round_trip(conditions),
                            static_cast<double>(conditions.jitter.count()) / 1000.0,
                            conditions.loss_percent, conditions.duplicate_percent,
                            conditions.reorder_percent,
                            static_cast<unsigned long long>(options.seed), settings.buffer_ticks,
                            settings.interpolation_ticks, settings.input_delay_ticks),
                 10, kViewHeight + 6, 20, RAYWHITE);
    } else {
        const auto& [blue, red] = options.conditions;
        DrawText(TextFormat("blue: round trip %.0f ms, loss %d%%; red: round trip %.0f ms, "
                            "loss %d%%; seed %llu, buffer %d, interp %d, delay %d",
                            round_trip(blue), blue.loss_percent, round_trip(red),
                            red.loss_percent, static_cast<unsigned long long>(options.seed),
                            settings.buffer_ticks, settings.interpolation_ticks,
                            settings.input_delay_ticks),
                 10, kViewHeight + 6, 20, RAYWHITE);
    }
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
    if (all.size() >= 2 && std::string_view(all[1]) == "--udp") {
        return app::run_online(all.subspan(2));
    }
    std::optional<Arguments> arguments = parse_arguments(all.subspan(1));
    if (!arguments) {
        std::fprintf(stderr,
                     "usage: latency_app [--record <file> | --replay <file> | --smoke <image.png>]\n"
                     "                   [--compare [--left <method>]] [--frames <directory>]\n"
                     "                   [options]\n"
                     "       latency_app --udp ...  (latency_app --udp alone for help)\n"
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
        arguments->network.settings.rules = recording.rules;  // Replay the same game.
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
        views = {View{.game = games[0].get(), .viewer = 0, .method = methods::name(arguments->left)},
                 View{.game = games[1].get(),
                      .viewer = 0,
                      .method = methods::name(options.settings.method)}};
    } else {
        add_game(options.settings.method);
        views = {View{.game = games[0].get(), .viewer = 0, .method = nullptr},
                 View{.game = games[0].get(), .viewer = 1, .method = nullptr}};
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
    recording.rules = options.settings.rules;
    sim::State without_network = sim::initial_state(options.settings.rules);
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
            return {with_mouse_aim(read_keyboard(kKeys[0]), game.screen(0).players[0].position, 0),
                    bots.next()[1]};
        }
        // Blue aims with the mouse; Red, without one, shoots straight ahead.
        return {with_mouse_aim(read_keyboard(kKeys[0]), game.screen(0).players[0].position, 0),
                read_keyboard(kKeys[1])};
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
            for (View& view : views) {
                view.tracers.remember(view.game->screen(view.viewer));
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
