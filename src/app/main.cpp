#include <raylib.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <charconv>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/online.hpp"
#include "app/tick_clock.hpp"
#include "app/view.hpp"
#include "bots/aimer.hpp"
#include "bots/duelist.hpp"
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
    // With --duel: the viewer's round trip and the hit rule, in the title.
    const char* label = nullptr;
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
    std::string title = std::string(kPlayerNames[viewer]) + "'s screen";
    if (view.label != nullptr) {
        title += std::string(", ") + view.label;
    } else if (view.method != nullptr) {
        title += std::string(", ") + view.method;
    }
    // The delay this peer plays with now: adaptive changes it during the
    // match, so the --delay setting is only where it starts.
    if (methods::peer_to_peer(game.settings().method)) {
        title += TextFormat(", delay %d", game.peer(viewer).input_delay());
    }
    draw_header(title.c_str(), viewer, keys, seen);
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

// keys[side]: the keys the player shown on that side pressed.
void draw(const std::array<View, 2>& views, const cli::Options& options, bool finished,
          const std::array<sim::PlayerInput, 2>& keys) {
    ClearBackground(DARKGRAY);
    for (int side = 0; side < 2; ++side) {
        const View& view = views[side];
        const methods::Session& game = *view.game;
        const int viewer = view.viewer;
        const int left = side * (kViewWidth + kGap);
        draw_view(view, left, finished, keys[side]);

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
                            "reordered %d%%, seed %llu, buffer %d, interp %d",
                            round_trip(conditions),
                            static_cast<double>(conditions.jitter.count()) / 1000.0,
                            conditions.loss_percent, conditions.duplicate_percent,
                            conditions.reorder_percent,
                            static_cast<unsigned long long>(options.seed), settings.buffer_ticks,
                            settings.interpolation_ticks),
                 10, kViewHeight + 6, 20, RAYWHITE);
    } else {
        const auto& [blue, red] = options.conditions;
        DrawText(TextFormat("blue: round trip %.0f ms, loss %d%%; red: round trip %.0f ms, "
                            "loss %d%%; seed %llu, buffer %d, interp %d",
                            round_trip(blue), blue.loss_percent, round_trip(red),
                            red.loss_percent, static_cast<unsigned long long>(options.seed),
                            settings.buffer_ticks, settings.interpolation_ticks),
                 10, kViewHeight + 6, 20, RAYWHITE);
    }
}

struct Arguments {
    Mode mode = Mode::kPlay;
    const char* path = nullptr;    // Unused in kPlay.
    bool compare = false;          // Blue's screen with --left and with --method.
    methods::Method left = methods::Method::kNaive;
    const char* frames = nullptr;  // Directory for one image per tick, or nullptr.
    bool duel = false;             // Both players are duelist bots, instant shots.
    bool aim = false;              // Both players are aiming bots, one pair per game.
    std::uint32_t from = 1;        // The first tick --frames saves.
    std::uint32_t ticks = kFrameTicks;  // How many ticks --frames saves.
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
        if (name == "--duel") {
            result.duel = true;
            arguments = arguments.subspan(1);
            continue;
        }
        if (name == "--aim") {
            result.aim = true;
            arguments = arguments.subspan(1);
            continue;
        }
        if (name == "--from" || name == "--ticks") {
            if (arguments.size() < 2) {
                return std::nullopt;
            }
            unsigned long value = 0;
            const std::string_view text = arguments[1];
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end != text.data() + text.size() || value < 1 ||
                value > 1'000'000) {
                return std::nullopt;
            }
            (name == "--from" ? result.from : result.ticks) = static_cast<std::uint32_t>(value);
            arguments = arguments.subspan(2);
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
    // A duel is played by bots, and not with --compare (one game, both screens).
    if (result.duel && (result.mode != Mode::kPlay || result.compare)) {
        return std::nullopt;
    }
    // Aiming bots play both seats: not with recorded keys, nor with the duelists.
    if (result.aim && (result.mode != Mode::kPlay || result.duel)) {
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
                     "                   [--compare [--left <method>]] [--duel | --aim]\n"
                     "                   [--frames <directory> [--from <tick>] [--ticks <n>]]\n"
                     "                   [options]\n"
                     "       latency_app --udp ...  (latency_app --udp alone for help)\n"
                     "  --compare  Blue's screen with the --left method (naive), and with --method\n"
                     "  --duel     both players are the duelist bots of latency_hit_tool, with\n"
                     "             instant shots: the same match as latency_hit_tool's\n"
                     "  --aim      both players are the aiming bots of latency_delay_tool --aim: the\n"
                     "             same match as latency_delay_tool's; with --compare each method\n"
                     "             has its own bots, so the keys differ as a human's would\n"
                     "  --frames   saves one image per tick, from tick --from (1) for --ticks\n"
                     "             ticks (%u), then exits\n%s",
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
    if (arguments->duel) {
        arguments->network.settings.rules.weapon = sim::Weapon::kHitscan;  // As latency_hit_tool.
    }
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
    std::array<std::string, 2> labels;
    if (arguments->duel) {
        for (int viewer = 0; viewer < sim::kPlayerCount; ++viewer) {
            const auto round_trip = options.conditions[viewer].latency.count() * 2 / 1000;
            labels[viewer] = TextFormat("%lld ms, %s", static_cast<long long>(round_trip),
                                        methods::name(options.settings.hit_rule));
            views[viewer].label = labels[viewer].c_str();
        }
    }
    const methods::Session& game = *games[0];
    const bool frames = arguments->frames != nullptr;
    const auto finished = [&] {
        if (mode == Mode::kSmoke) {
            return game.elapsed_ticks() >= kSmokeTicks;
        }
        if (frames) {
            return game.elapsed_ticks() >= arguments->from + arguments->ticks - 1;
        }
        return sim::match_over(game.true_state());
    };

    // A recording holds the keys the players pressed, tick by tick, and the
    // states of the same game without a network, so that replay_tool can check
    // it. Replaying presses the same keys at the same times, through the
    // network: the result differs from the recording as soon as there is delay.
    bots::RandomInputs bots(kSmokeSeed);
    bots::Duelist duelists(options.seed);  // Drawn from the match seed, as in latency_hit_tool.
    // With --aim, each game has its own aiming bots, with latency_delay_tool's
    // seed, looking at that game's screens: each game is the match
    // latency_delay_tool --aim plays with the same options.
    std::vector<bots::Aimer> aimers(games.size(), bots::Aimer(kSmokeSeed));
    recording.rules = options.settings.rules;
    sim::State without_network = sim::initial_state(options.settings.rules);
    const auto pressed_keys = [&]() -> sim::Inputs {
        if (mode == Mode::kReplay) {
            return game.elapsed_ticks() < recording.inputs.size()
                       ? recording.inputs[game.elapsed_ticks()]
                       : sim::Inputs{};
        }
        if (arguments->duel) {
            return duelists.next({&game.screen(0), &game.screen(1)});
        }
        if (arguments->aim) {
            return {};  // Each game's bots choose its keys.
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
    std::vector<sim::Inputs> keys(games.size());  // What each game was given this tick.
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
            for (std::size_t index = 0; index < games.size(); ++index) {
                methods::Session& each = *games[index];
                // As latency_delay_tool: after the end, the last keys stay held.
                if (!arguments->aim) {
                    keys[index] = pressed;
                } else if (!sim::match_over(each.true_state())) {
                    keys[index] = aimers[index].next({&each.screen(0), &each.screen(1)});
                }
                each.tick(keys[index]);
            }
            for (View& view : views) {
                view.tracers.remember(view.game->screen(view.viewer));
            }
        }

        const bool last = fixed_steps && finished();
        BeginDrawing();
        // In --compare each side shows its own game, else both show game 0.
        std::array<sim::PlayerInput, 2> shown{};
        for (std::size_t side = 0; side < shown.size(); ++side) {
            shown[side] = keys[arguments->compare ? side : 0][static_cast<std::size_t>(views[side].viewer)];
        }
        draw(views, options, finished(), shown);
        // Named by tick, as latency_hit_tool --hits numbers its events.
        if (frames && frame < game.elapsed_ticks()) {
            frame = game.elapsed_ticks();
            if (frame >= arguments->from) {
                ok = ok && save_frame(TextFormat("%s/frame_%05u.png", arguments->frames, frame));
            }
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
