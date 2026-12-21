#include "app/online.hpp"

#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include "app/tick_clock.hpp"
#include "app/view.hpp"
#include "bots/random_inputs.hpp"
#include "cli/options.hpp"
#include "online/peer_link.hpp"

namespace app {

namespace {

constexpr std::uint64_t kBotSeed = 2026;
// After the last tick is confirmed, keep sending this long, so that the other
// player gets the last keys and hashes too.
constexpr auto kLinger = std::chrono::seconds(1);

constexpr const char* kUsage =
    "usage: latency_app --udp --player <0|1> [--local a.b.c.d:port] [--remote a.b.c.d:port]\n"
    "                   [--bot] [--end-image <image.png>] [options]\n"
    "  one window per player, rollback over UDP (adaptive with --method adaptive); on\n"
    "  one machine, player N listens on 127.0.0.1:700N. Blue plays with W A S D and\n"
    "  Space, Red with the arrows and Enter, in their own window. --bot lets a bot\n"
    "  play. --end-image saves the last frame and closes the window once the match\n"
    "  is over.\n"
    "network conditions are added on top of the real network; ";

struct Arguments {
    int player = -1;
    bool bot = false;
    const char* end_image = nullptr;
    std::optional<net::Address> local;
    std::optional<net::Address> remote;
    cli::Options options;
};

std::optional<Arguments> parse_arguments(std::span<const char* const> arguments) {
    Arguments result;
    while (!arguments.empty()) {
        const std::string_view name = arguments[0];
        if (name == "--bot") {
            result.bot = true;
            arguments = arguments.subspan(1);
            continue;
        }
        if (name != "--player" && name != "--local" && name != "--remote" && name != "--end-image") {
            break;
        }
        if (arguments.size() < 2) {
            return std::nullopt;
        }
        const std::string_view text = arguments[1];
        if (name == "--player") {
            if (text != "0" && text != "1") {
                return std::nullopt;
            }
            result.player = text == "0" ? 0 : 1;
        } else if (name == "--end-image") {
            result.end_image = arguments[1];
        } else {
            const auto address = net::parse_address(text);
            if (!address) {
                return std::nullopt;
            }
            (name == "--local" ? result.local : result.remote) = address;
        }
        arguments = arguments.subspan(2);
    }
    const auto options = cli::parse_options(arguments);
    if (!options || result.player < 0) {
        return std::nullopt;
    }
    result.options = *options;
    return result;
}

void draw(const online::PeerLink& link, const online::Config& config, sim::PlayerInput keys,
          bool finished, const Tracers& tracers) {
    const int viewer = config.player;
    const methods::RollbackPeer& peer = link.peer();
    const sim::State& seen = peer.screen().state;

    ClearBackground(DARKGRAY);
    begin_view(0);
    // No hollow circles: no machine knows the real game before both keys arrive.
    draw_state(seen, nullptr);
    tracers.draw(seen);
    draw_header(TextFormat("%s's screen, %s over UDP", kPlayerNames[viewer],
                           methods::name(config.settings.method)),
                viewer, keys, seen);
    if (!link.connected()) {
        const char* text = link.refused()
                               ? TextFormat("refused: %s", link.refused()->c_str())
                               : TextFormat("waiting for the other player on %s",
                                            net::to_string(config.remote).c_str());
        DrawText(text, 12, kArenaHeight / 2, 24, DARKGRAY);
    } else if (finished) {
        DrawText("end", kArenaWidth / 2 - 20, kArenaHeight / 2, 30, DARKGRAY);
    }
    end_view();

    const methods::ClientMetrics& client = peer.metrics();
    const online::LinkMetrics& metrics = link.metrics();
    const net::Conditions& c = config.conditions;
    DrawText(TextFormat("added: round trip %.0f ms, loss %d%%; delay %d, limit %d",
                        static_cast<double>(c.latency.count()) * 2.0 / 1000.0, c.loss_percent,
                        peer.input_delay(), config.settings.rollback_limit),
             10, kViewHeight + 6, 20, RAYWHITE);
    const std::optional<std::uint32_t> desync = peer.desync_tick();
    DrawText(TextFormat("tick %u, confirmed %u, %s", seen.tick, peer.confirmed_tick(),
                        desync ? TextFormat("DESYNC at tick %u", *desync) : "in sync"),
             10, kViewHeight + 30, 20, desync ? RED : RAYWHITE);
    DrawText(TextFormat("rollbacks: %zu, waits: %d, opponent's jumps: %d", client.rollbacks.size(),
                        client.limit_waits + client.sync_waits, metrics.opponent_jumps),
             10, kViewHeight + 56, 20, LIGHTGRAY);
    DrawText(TextFormat("packets: %d sent, %d lost on the way", link.impairment_stats().sent,
                        link.impairment_stats().lost),
             10, kViewHeight + 82, 20, LIGHTGRAY);
}

}  // namespace

int run_online(std::span<const char* const> all) {
    const auto arguments = parse_arguments(all);
    if (!arguments) {
        std::fprintf(stderr, "%s%s", kUsage, cli::kUsage);
        return 2;
    }
    online::Config config = online::local_config(arguments->player);
    config.local = arguments->local.value_or(config.local);
    config.remote = arguments->remote.value_or(config.remote);
    // Added to the packets this player sends: with two values, each process
    // takes its own, as both players do in the simulated rollback link.
    config.conditions = arguments->options.conditions[arguments->player];
    config.seed = arguments->options.seed;
    config.settings = arguments->options.settings;
    // Rollback, or adaptive if asked for: the two methods without a server.
    if (!methods::peer_to_peer(config.settings.method)) {
        config.settings.method = methods::Method::kRollback;
    }
    std::string error;
    const auto link = online::PeerLink::open(config, error);
    if (!link) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(kViewWidth, kViewHeight + kStatusHeight,
               TextFormat("LatencyTest, %s", kPlayerNames[config.player]));
    if (!IsWindowReady()) {
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    const Clock::time_point opened = Clock::now();
    Clock::time_point previous = opened;
    std::optional<Clock::time_point> finished;
    bots::RandomInputs bots(kBotSeed);
    TickClock clock;
    sim::PlayerInput keys{};
    Tracers tracers;
    bool ok = true;
    while (!WindowShouldClose()) {
        const Clock::time_point now = Clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous);
        previous = now;
        link->poll(std::chrono::duration_cast<net::Time>(now - opened));
        if (link->connected()) {
            const int ticks = clock.advance(elapsed.count());
            for (int i = 0; i < ticks; ++i) {
                const sim::Vec2 own = link->peer().screen().state.players[config.player].position;
                keys = arguments->bot
                           ? bots.next()[config.player]
                           : with_mouse_aim(read_keyboard(kKeys[config.player]), own, 0);
                link->tick(keys);
                tracers.remember(link->peer().screen().state);
            }
        }
        if (!finished && link->peer().confirmed_tick() == sim::kMatchTicks) {
            finished = now;
        }
        const bool last = arguments->end_image != nullptr && finished && now - *finished > kLinger;

        BeginDrawing();
        draw(*link, config, keys, finished.has_value(), tracers);
        if (last) {
            ok = save_frame(arguments->end_image);
        }
        EndDrawing();
        if (last) {
            break;
        }
    }
    CloseWindow();
    return ok && !link->peer().desync_tick() ? 0 : 1;
}

}  // namespace app
