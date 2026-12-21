#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <tuple>
#include <cmath>
#include <utility>
#include <vector>

#include "bots/duelist.hpp"
#include "bots/random_inputs.hpp"
#include "methods/session.hpp"

using namespace std::chrono_literals;

namespace {

// A budget of 2 and no smoothing, whatever the defaults: the cases below
// were worked out for these values.
methods::Settings adaptive(sim::Weapon weapon, sim::Arena arena, int first_delay = 2) {
    return {.method = methods::Method::kAdaptive,
            .rules = {.weapon = weapon, .arena = arena},
            .input_delay_ticks = first_delay,
            .guess_budget_ticks = 2,
            .smooth_ticks = 0};
}

net::Conditions one_way(std::chrono::milliseconds latency) {
    net::Conditions conditions;
    conditions.latency = latency;
    return conditions;
}

// A whole match, duelists with instant shots or random bots with bullets,
// then 2 s more to let the last packets arrive.
void play_match(methods::Session& game, std::uint64_t seed) {
    bots::Duelist duelists(seed);
    bots::RandomInputs random(seed);
    const bool duel = game.settings().rules.weapon == sim::Weapon::kHitscan;
    sim::Inputs pressed{};
    while (!sim::match_over(game.true_state())) {
        pressed = duel ? duelists.next({&game.screen(0), &game.screen(1)}) : random.next();
        game.tick(pressed);
    }
    for (int i = 0; i < 120; ++i) {
        game.tick(pressed);
    }
}

// The game played again from the keys each peer played: element t is the
// state after tick t.
std::vector<sim::State> replay(const methods::Session& game) {
    std::vector<sim::State> states{sim::initial_state(game.settings().rules)};
    while (states.back().tick < sim::kMatchTicks) {
        const std::uint32_t tick = states.back().tick + 1;
        states.push_back(sim::step(
            states.back(), {game.peer(0).own_input(tick), game.peer(1).own_input(tick)}));
    }
    return states;
}

}  // namespace

TEST_CASE("on a perfect network, the delay goes to 0 at the first round start") {
    methods::Session game(net::Conditions{}, 1,
                          adaptive(sim::Weapon::kHitscan, sim::Arena::kPeek));
    play_match(game, 1);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::RollbackPeer& peer = game.peer(player);
        const methods::ClientMetrics& metrics = peer.metrics();
        // A key sent at tick T is acknowledged in the message of tick T + 1.
        REQUIRE_FALSE(metrics.round_trips.empty());
        CHECK(std::ranges::all_of(metrics.round_trips, [](int trip) { return trip == 1; }));
        CHECK(peer.input_delay() == 0);
        REQUIRE(metrics.delay_changes.size() == 1);
        CHECK(metrics.delay_changes[0].from == 2);
        CHECK(metrics.delay_changes[0].to == 0);
        CHECK(metrics.delay_changes[0].frame < sim::kFreezeTicks);
    }
}

TEST_CASE("starting at 0 on a perfect network, the delay never changes") {
    methods::Session game(net::Conditions{}, 1,
                          adaptive(sim::Weapon::kHitscan, sim::Arena::kPeek, 0));
    play_match(game, 1);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        CHECK(game.peer(player).input_delay() == 0);
        CHECK(game.peer(player).metrics().delay_changes.empty());
    }
}

TEST_CASE("at 200 ms round trip and a budget of 2, the delay is 4 from the first round") {
    // 100 ms each way is 6 ticks: 13 ticks for a key and its answer, a one-way
    // trip of 6, minus the 2 ticks guessed.
    methods::Session game(one_way(100ms), 1, adaptive(sim::Weapon::kHitscan, sim::Arena::kCrossing));
    play_match(game, 1);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::RollbackPeer& peer = game.peer(player);
        CHECK(peer.round_trip() == 13);
        CHECK(peer.input_delay() == 4);
        REQUIRE_FALSE(peer.metrics().delay_changes.empty());
        CHECK(peer.metrics().delay_changes[0].frame < sim::kFreezeTicks);
        CHECK(peer.metrics().delay_changes.back().to == 4);
    }
}

TEST_CASE("with the defaults, the delay is 0 at the target conditions and 1 at 200 ms") {
    // A budget of 5: one-way trips of 5 and 6 ticks (11 and 14 for a key and
    // its answer), jitter and losses included.
    const methods::Settings defaults{.method = methods::Method::kAdaptive,
                                     .rules = {.weapon = sim::Weapon::kHitscan,
                                               .arena = sim::Arena::kCrossing}};
    CHECK(defaults.guess_budget_ticks == 5);
    CHECK(defaults.smooth_ticks == 3);
    for (const auto& [latency, delay] : {std::pair{75ms, 0}, std::pair{100ms, 1}}) {
        net::Conditions conditions = net::kTargetConditions;
        conditions.latency = latency;
        methods::Session game(conditions, 1, defaults);
        play_match(game, 1);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            CAPTURE(latency.count());
            CHECK(game.peer(player).input_delay() == delay);
            CHECK(game.peer(player).metrics().limit_waits < 60);
        }
    }
}

TEST_CASE("with slow bullets, the delay is chosen once, after one second") {
    methods::Session game(one_way(100ms), 1, adaptive(sim::Weapon::kBullets, sim::Arena::kOpen));
    play_match(game, 1);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const methods::RollbackPeer& peer = game.peer(player);
        REQUIRE(peer.metrics().delay_changes.size() == 1);
        CHECK(peer.metrics().delay_changes[0].frame == sim::kTicksPerSecond);
        CHECK(peer.input_delay() == 4);
        CHECK_FALSE(peer.desync_tick().has_value());
    }
    CHECK(game.peer(0).state() == game.true_state());
}

TEST_CASE("changing delays keep both peers on the same game, and touch only frozen ticks") {
    // 96 matches, as the desync check of step 5: four arenas, three networks,
    // eight seeds. Jitter and losses make the round trip, and so the delay,
    // move from round to round.
    net::Conditions slow = net::kTargetConditions;
    slow.latency = 100ms;
    const net::Conditions networks[] = {net::kTargetConditions, slow, one_way(15ms)};
    int changes = 0;
    for (const sim::Arena arena :
         {sim::Arena::kOpen, sim::Arena::kWalls, sim::Arena::kPeek, sim::Arena::kCrossing}) {
        for (const net::Conditions& network : networks) {
            for (std::uint64_t seed = 1; seed <= 8; ++seed) {
                CAPTURE(static_cast<int>(arena));
                CAPTURE(network.latency.count());
                CAPTURE(seed);
                methods::Session game(network, seed, adaptive(sim::Weapon::kHitscan, arena));
                play_match(game, seed);
                const sim::State& truth = game.true_state();
                REQUIRE(truth.tick == sim::kMatchTicks);
                CHECK(game.peer(0).confirmed_hashes() == game.peer(1).confirmed_hashes());
                const std::vector<sim::State> states = replay(game);
                CHECK(states.back() == truth);
                for (int player = 0; player < sim::kPlayerCount; ++player) {
                    const methods::RollbackPeer& peer = game.peer(player);
                    CHECK(peer.state() == truth);
                    CHECK_FALSE(peer.desync_tick().has_value());
                    // Every tick whose keys a change touched has the player
                    // frozen: the keys of tick t do nothing if the cooldown
                    // after tick t - 1 is above kFireCooldownTicks + 1.
                    for (const auto& change : peer.metrics().delay_changes) {
                        ++changes;
                        const int touched =
                            change.to > change.from ? change.to : 2 * change.from - change.to;
                        for (int ahead = 1; ahead <= touched; ++ahead) {
                            const sim::State& before = states[change.frame + ahead - 1];
                            CHECK(before.players[player].cooldown > sim::kFireCooldownTicks + 1);
                        }
                    }
                }
            }
        }
    }
    MESSAGE("delay changes checked: ", changes);
    CHECK(changes > 96);
}

namespace {

struct Watched {
    std::vector<std::uint64_t> hashes;  // Each peer's confirmed hashes, one after the other.
    // Opponent jumps within a round, both screens: moves of more than two
    // steps between two screens of the same round. A round that starts or
    // is taken back always moves them at once.
    int jumps = 0;
    double largest_jump = 0.0;  // In pixels.
    double largest_offset = 0.0;        // The farthest a glided opponent was shown, in pixels.
    std::size_t glided = 0;             // Ticks the opponent glided, both screens.
    bool screens_are_games = true;      // Every screen showed the peer's own game.
};

// Random bots, whose keys do not depend on the screens: smoothing cannot
// change the game.
Watched watch(std::uint64_t seed, int smooth) {
    methods::Settings settings = adaptive(sim::Weapon::kBullets, sim::Arena::kOpen);
    settings.smooth_ticks = smooth;
    methods::Session game(net::kTargetConditions, seed, settings);
    bots::RandomInputs bots(seed);
    Watched watched;
    const double step = static_cast<double>(sim::kPlayerSpeed) / sim::kUnitsPerPixel;
    std::array<sim::State, sim::kPlayerCount> last{game.screen(0), game.screen(1)};
    while (!sim::match_over(game.true_state())) {
        game.tick(bots.next());
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const sim::State& shown = game.screen(player);
            watched.screens_are_games = watched.screens_are_games && shown == game.peer(player).state();
            const sim::Vec2 from = last[player].players[1 - player].position;
            const sim::Vec2 to = shown.players[1 - player].position;
            const double moved = std::hypot(static_cast<double>(to.x - from.x),
                                            static_cast<double>(to.y - from.y)) /
                                 sim::kUnitsPerPixel;
            if (methods::rounds_played(shown) == methods::rounds_played(last[player]) &&
                moved > 2 * step) {
                ++watched.jumps;
                watched.largest_jump = std::max(watched.largest_jump, moved);
            }
            last[player] = shown;
        }
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const auto& hashes = game.peer(player).confirmed_hashes();
        watched.hashes.insert(watched.hashes.end(), hashes.begin(), hashes.end());
        const std::vector<double>& offsets = game.client_metrics(player).glide_offsets;
        watched.glided += offsets.size();
        for (const double offset : offsets) {
            watched.largest_offset = std::max(watched.largest_offset, offset);
        }
    }
    return watched;
}

}  // namespace

TEST_CASE("smoothing changes what the screen shows, never the game") {
    for (std::uint64_t seed = 1; seed <= 3; ++seed) {
        CAPTURE(seed);
        const Watched sharp = watch(seed, 0);
        const Watched smooth = watch(seed, 4);
        MESSAGE("seed ", seed, ": opponent jumps ", sharp.jumps, " -> ", smooth.jumps,
                ", largest ", sharp.largest_jump, " px -> ", smooth.largest_jump,
                " px, ticks glided ", smooth.glided, ", farthest shown ", smooth.largest_offset,
                " px");
        CHECK(sharp.screens_are_games);
        CHECK(sharp.glided == 0);
        CHECK_FALSE(smooth.screens_are_games);
        CHECK(smooth.hashes == sharp.hashes);
        // A glide spreads a jump over several ticks, each still above the
        // 8 px a jump is counted from when the gap is large: the count drops
        // little, the size a lot.
        CHECK(smooth.jumps < sharp.jumps);
        CHECK(smooth.largest_jump * 2 < sharp.largest_jump);
        // Each glided tick moves the opponent by their own step, at most
        // two of them (rounded), plus a quarter of the gap the glide started
        // from. Its first tick already closed a quarter: the gap was at most
        // 4/3 of the farthest shown.
        const double step = static_cast<double>(sim::kPlayerSpeed) / sim::kUnitsPerPixel;
        CHECK(smooth.largest_jump <= 2 * step + smooth.largest_offset / 3 + 1);
    }
}

namespace {

// A match on a perfect network where Blue presses a new key every `hold`
// ticks (its number, written in the aim, which slow bullets ignore: Blue
// never fires). Returns the keys no tick of the game ever played, among those
// whose ticks could still fit before the end of the match, and Blue's delay
// at the end.
struct Played {
    std::vector<std::uint32_t> never;
    int delay_end = 0;
};

Played keys_played(const methods::Settings& settings, std::uint32_t hold,
                   const net::Conditions& conditions = {}) {
    methods::Session game(conditions, 1, settings);
    std::uint32_t pressed_at = 0;
    while (!sim::match_over(game.true_state())) {
        ++pressed_at;
        const std::uint32_t number = (pressed_at - 1) / hold + 1;
        const sim::PlayerInput key{.aim_x = static_cast<std::int8_t>(number & 0x7f),
                                   .aim_y = static_cast<std::int8_t>(number >> 7)};
        game.tick({key, sim::PlayerInput{}});
    }
    std::vector<bool> played(pressed_at + 1, false);
    for (std::uint32_t tick = 1; tick <= sim::kMatchTicks; ++tick) {
        const sim::PlayerInput key = game.peer(0).own_input(tick);
        const auto number = static_cast<std::uint32_t>(key.aim_x) |
                            (static_cast<std::uint32_t>(key.aim_y) << 7);
        if (number <= pressed_at) {
            played[number] = true;
        }
    }
    Played result{.never = {}, .delay_end = game.peer(0).input_delay()};
    const auto last_tick = sim::kMatchTicks - static_cast<std::uint32_t>(result.delay_end);
    for (std::uint32_t number = 1; number <= (last_tick - 1) / hold + 1; ++number) {
        if (!played[number]) {
            result.never.push_back(number);
        }
    }
    return result;
}

}  // namespace

TEST_CASE("with slow bullets, lowering the delay loses no key") {
    // Rollback keeps its delay of 2: every key is played, 2 ticks late.
    const methods::Settings rollback{.method = methods::Method::kRollback,
                                     .rules = {.weapon = sim::Weapon::kBullets},
                                     .input_delay_ticks = 2};
    CHECK(keys_played(rollback, 1).never.empty());
    const methods::Settings settings = adaptive(sim::Weapon::kBullets, sim::Arena::kOpen);
    // A new key at every tick: no tick repeats the last keys, so adaptive
    // never lowers its delay of 2, and loses nothing.
    const Played every_tick = keys_played(settings, 1);
    CHECK(every_tick.never.empty());
    CHECK(every_tick.delay_end == 2);
    // A key held 4 ticks: adaptive goes from 2 to 0, one tick at a time,
    // each where the key repeats, and every key is still played.
    const Played held = keys_played(settings, 4);
    CHECK(held.never.empty());
    CHECK(held.delay_end == 0);
}

namespace {

// A perfect network whose round trip goes from `from` to `to` at 20 s.
net::Conditions route_change(std::chrono::milliseconds from, std::chrono::milliseconds to) {
    net::Conditions conditions = one_way(from / 2);
    conditions.change_at = 20s;
    conditions.changed_latency = to / 2;
    return conditions;
}

constexpr std::uint32_t kChangeFrame = 20 * sim::kTicksPerSecond;

}  // namespace

// With a budget of 2: delay 0 at 50 ms, 4 at 200 ms (one way 6 ticks).
TEST_CASE("with slow bullets and follow, the delay follows the round trip both ways") {
    methods::Settings settings = adaptive(sim::Weapon::kBullets, sim::Arena::kOpen);
    for (const auto& [from, to, before, after] :
         {std::tuple{50ms, 200ms, 0, 4}, std::tuple{200ms, 50ms, 4, 0}}) {
        CAPTURE(from.count());
        for (const methods::Adapt adapt : {methods::Adapt::kOnce, methods::Adapt::kFollow}) {
            CAPTURE(methods::name(adapt));
            settings.adapt = adapt;
            methods::Session game(route_change(from, to), 1, settings);
            play_match(game, 1);
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                CAPTURE(player);
                const methods::RollbackPeer& peer = game.peer(player);
                CHECK_FALSE(peer.desync_tick().has_value());
                const auto& changes = peer.metrics().delay_changes;
                REQUIRE_FALSE(changes.empty());
                // Before the change, the delay of the first round trip.
                int delay = 2;
                for (const methods::ClientMetrics::DelayChange& change : changes) {
                    if (change.frame < kChangeFrame) {
                        delay = change.to;
                    }
                }
                CHECK(delay == before);
                if (adapt == methods::Adapt::kOnce) {
                    CHECK(changes.back().frame < kChangeFrame);
                    CHECK(peer.input_delay() == before);
                    continue;
                }
                CHECK(peer.input_delay() == after);
                // Up at once, about two looks after the change; down one tick
                // at a time, where the random keys repeat.
                const auto first_after = std::ranges::find_if(
                    changes, [](const auto& change) { return change.frame > kChangeFrame; });
                REQUIRE(first_after != changes.end());
                CAPTURE(first_after->frame);
                CHECK(first_after->frame <= kChangeFrame + 3 * sim::kTicksPerSecond);
                if (after > before) {
                    CHECK(first_after->to == after);
                }
                CHECK(changes.back().frame <= kChangeFrame + 10 * sim::kTicksPerSecond);
            }
            CHECK(game.peer(0).state() == game.true_state());
            CHECK(game.peer(1).state() == game.true_state());
        }
    }
}

TEST_CASE("with slow bullets and follow, a changing round trip loses no key") {
    methods::Settings settings = adaptive(sim::Weapon::kBullets, sim::Arena::kOpen);
    settings.adapt = methods::Adapt::kFollow;
    // Up: the delay rises at once, repeating the last keys.
    const Played up = keys_played(settings, 1, route_change(50ms, 200ms));
    CHECK(up.never.empty());
    CHECK(up.delay_end == 4);
    // Down: keys held 4 ticks, so the delay can go down where they repeat.
    const Played down = keys_played(settings, 4, route_change(200ms, 50ms));
    CHECK(down.never.empty());
    CHECK(down.delay_end == 0);
}
