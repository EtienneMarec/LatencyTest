#include "methods/session.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "methods/naive.hpp"
#include "methods/prediction.hpp"
#include "protocol/messages.hpp"

namespace methods {

namespace {

std::unique_ptr<Client> make_client(int player, const Settings& settings) {
    switch (settings.method) {
        case Method::kNaive:
            return std::make_unique<NaiveClient>(player, settings.rules);
        case Method::kPrediction:
            return std::make_unique<PredictionClient>(player, settings);
        case Method::kRollback:
        case Method::kAdaptive:
            return nullptr;
    }
    return nullptr;
}

std::unique_ptr<RollbackPeer> make_peer(int player, const Settings& settings) {
    if (!peer_to_peer(settings.method)) {
        return nullptr;
    }
    return std::make_unique<RollbackPeer>(player, settings);
}

double distance_in_pixels(sim::Vec2 a, sim::Vec2 b) {
    const double dx = static_cast<double>(a.x) - static_cast<double>(b.x);
    const double dy = static_cast<double>(a.y) - static_cast<double>(b.y);
    return std::sqrt(dx * dx + dy * dy) / sim::kUnitsPerPixel;
}

// The arenas where one player moves and the other holds.
bool duel_arena(sim::Arena arena) {
    return arena == sim::Arena::kPeek || arena == sim::Arena::kCrossing;
}

}  // namespace

Session::Session(const net::Conditions& conditions, std::uint64_t seed, const Settings& settings)
    : Session(PlayerConditions{conditions, conditions}, util::Random(seed), settings) {}

Session::Session(const PlayerConditions& conditions, std::uint64_t seed, const Settings& settings)
    : Session(conditions, util::Random(seed), settings) {}

Session::Session(const PlayerConditions& conditions, util::Random seeds, const Settings& settings)
    : settings_(settings),
      server_(settings.buffer_ticks, settings.rules,
              settings.method == Method::kPrediction ? settings.hit_rule : HitRule::kPresent,
              settings.rewind_limit_ticks, settings.claim, settings.rewind_threshold_ticks,
              settings.pace),
      clients_{make_client(0, settings), make_client(1, settings)},
      peers_{make_peer(0, settings), make_peer(1, settings)},
      reference_(sim::initial_state(settings.rules)),
      // Seeds drawn in the same order as with one network for both, so that
      // equal conditions give the same luck.
      networks_{{{conditions[0], peer_to_peer(settings.method) ? conditions[1] : conditions[0],
                  seeds.next()},
                 {conditions[1], conditions[1], seeds.next()}}} {
    if (rollback()) {
        // The keys of the first ticks are empty on both machines.
        const auto first = static_cast<std::uint32_t>(
            std::clamp(settings.input_delay_ticks, 0, static_cast<int>(sim::kMatchTicks)));
        for (Player& player : players_) {
            player.played.resize(sim::kMatchTicks + 1);
            player.pressed_at.resize(sim::kMatchTicks + 1);
            player.newest_played = first;
        }
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        record_frame(player);
    }
}

// Within one tick, things happen in this order, so that on a perfect network
// a key pressed at tick T is on screen at tick T, as in a local game.
void Session::tick(const sim::Inputs& pressed) {
    ++elapsed_ticks_;
    const net::Time now{std::int64_t{elapsed_ticks_} * 1'000'000 / sim::kTicksPerSecond};
    for (net::SimulatedNetwork& network : networks_) {
        network.advance_to(now);
    }
    if (rollback()) {
        run_peers(pressed);
    } else {
        // Each client's work is its sending, then its receiving and drawing.
        std::array<std::int64_t, sim::kPlayerCount> client_work{};
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            record_keys(player, pressed[player]);
            const std::int64_t started = read_clock();
            send_keys(player, pressed[player]);
            client_work[player] += read_clock() - started;
        }
        const sim::State before = server_.state();
        const std::int64_t started = read_clock();
        run_server();
        record_work(kServerMachine, read_clock() - started);
        if (server_.state().tick != before.tick) {
            judge_real_tick(before, server_.state(),
                            {server_.played_tick(0), server_.played_tick(1)}, server_.context());
            for (int player = 0; player < sim::kPlayerCount; ++player) {
                if (const std::optional<int> ticks = server_.rewound(player)) {
                    ++players_[player].metrics.shots_rewound;
                    players_[player].metrics.rewind_ticks.push_back(*ticks);
                }
            }
        }
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            const std::int64_t receiving = read_clock();
            receive_states(player);
            record_work(player, client_work[player] + read_clock() - receiving);
        }
    }
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        measure_delays(player);
        measure_screen(player);
        record_frame(player);
        if (tracing()) {
            trace_screen(player);
        }
    }
    // A key change is seen once the screen it was waited on shows it.
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        Player& presser = players_[player];
        const auto pop_seen = [&](std::deque<std::uint32_t>& waiting, std::uint32_t seen,
                                  std::vector<int>& delays) {
            while (!waiting.empty() && waiting.front() <= seen) {
                delays.push_back(static_cast<int>(elapsed_ticks_ - waiting.front()));
                waiting.pop_front();
            }
        };
        pop_seen(presser.waiting_own, presser.seen[player], presser.metrics.own_delays);
        pop_seen(presser.waiting_opponent, players_[1 - player].seen[player],
                 presser.metrics.opponent_delays);
    }
}

// For measuring: every key held, and the changes to wait for on screen.
void Session::record_keys(int player, sim::PlayerInput pressed) {
    Player& client = players_[player];
    const sim::PlayerInput previous =
        client.pressed.empty() ? sim::PlayerInput{} : client.pressed.back();
    if (pressed != previous) {
        client.waiting_own.push_back(elapsed_ticks_);
        client.waiting_opponent.push_back(elapsed_ticks_);
    }
    client.pressed.push_back(pressed);
}

void Session::record_work(int machine, std::int64_t nanoseconds, int replayed_ticks) {
    if (clock_ != nullptr) {
        work_[machine].push_back({nanoseconds, replayed_ticks});
    }
}

// The client sends the keys held now at every tick, changed or not, with the
// ones of its previous ticks: a lost packet is made up for by the next one.
void Session::send_keys(int player, sim::PlayerInput pressed) {
    Player& client = players_[player];
    protocol::InputMessage& message = client.sent;
    for (int i = protocol::kInputHistory - 1; i > 0; --i) {
        message.inputs[i] = message.inputs[i - 1];
        message.view_ticks[i] = message.view_ticks[i - 1];
        message.claims[i] = message.claims[i - 1];
    }
    message.inputs[0] = pressed;
    message.claims[0] = (pressed.buttons & sim::kFire) != 0 && claims()
                            ? clients_[player]->claim(pressed)
                            : protocol::Claim{};
    // The screen the key was pressed on: this tick's update has not run yet.
    message.view_ticks[0] = clients_[player]->screen().opponent_tick;
    message.tick = elapsed_ticks_;
    const int history = std::clamp(settings_.input_history_ticks, 1, protocol::kInputHistory);
    message.count = static_cast<std::uint8_t>(
        std::min<std::uint32_t>(elapsed_ticks_, static_cast<std::uint32_t>(history)));
    send(networks_[player].endpoint(kClient), protocol::encode(message), 'i', player,
         kServerMachine, message.tick - message.count + 1, message.tick);
}

void Session::run_server() {
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        net::Transport& endpoint = networks_[player].endpoint(kServer);
        while (const auto packet = endpoint.receive()) {
            if (const auto message = protocol::decode_input(arrived(*packet))) {
                server_.receive(player, *message);
            }
        }
    }
    const protocol::StateMessage state = server_.tick();
    const auto bytes = protocol::encode(state);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        send(networks_[player].endpoint(kServer), bytes, 's', kServerMachine, player,
             state.state.tick, state.state.tick);
    }
}

void Session::receive_states(int player) {
    std::vector<protocol::StateMessage> received;
    net::Transport& endpoint = networks_[player].endpoint(kClient);
    while (const auto packet = endpoint.receive()) {
        if (auto message = protocol::decode_state(arrived(*packet))) {
            // Sent back with the next keys, for the server to measure the
            // round trip.
            players_[player].sent.server_tick =
                std::max(players_[player].sent.server_tick, message->state.tick);
            received.push_back(*message);
        }
    }
    clients_[player]->update(elapsed_ticks_, players_[player].pressed.back(), received);
}

// Each peer takes its keys and sends them to the other; once both have sent,
// each plays with what has arrived. On a perfect network both get the other's
// keys of this tick at once, as in a local game.
void Session::run_peers(const sim::Inputs& pressed) {
    const auto started = [&](int player) {
        return player == 0 || elapsed_ticks_ > static_cast<std::uint32_t>(settings_.late_start_ticks);
    };
    // Each peer's work is its sending, then its receiving and playing.
    std::array<std::int64_t, sim::kPlayerCount> peer_work{};
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        record_keys(player, pressed[player]);
        if (!started(player)) {
            continue;
        }
        const std::int64_t sending = read_clock();
        RollbackPeer& peer = *peers_[player];
        const auto message = peer.begin_tick(pressed[player]);
        if (message) {
            send(networks_[0].endpoint(player), protocol::encode(*message), 'p', player,
                 1 - player,
                 message->resend_count > 0 ? message->resend_tick : message->tick - message->count + 1,
                 message->tick);
        }
        peer_work[player] = read_clock() - sending;
        if (peer.took_keys() && peer.newest_input_tick() > players_[player].newest_played) {
            // After the input delay was raised, the ticks in between repeat
            // the keys of the last one, pressed when it was.
            Player& keys = players_[player];
            const std::uint32_t last = keys.newest_played;
            keys.newest_played = peer.newest_input_tick();
            for (std::uint32_t tick = last + 1; tick < keys.newest_played; ++tick) {
                keys.played[tick] = peer.own_input(tick);
                keys.pressed_at[tick] = keys.pressed_at[last];
            }
            keys.played[keys.newest_played] = pressed[player];
            keys.pressed_at[keys.newest_played] = elapsed_ticks_;
        }
    }
    advance_reference();
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        if (!started(player)) {
            continue;
        }
        const std::int64_t receiving = read_clock();
        std::vector<protocol::PeerMessage> received;
        net::Transport& endpoint = networks_[0].endpoint(player);
        while (const auto packet = endpoint.receive()) {
            if (const auto message = protocol::decode_peer(arrived(*packet))) {
                received.push_back(*message);
            }
        }
        RollbackPeer& peer = *peers_[player];
        const std::size_t rollbacks = peer.metrics().rollbacks.size();
        peer.end_tick(received);
        const std::int64_t worked = peer_work[player] + read_clock() - receiving;
        // At most one rollback per tick.
        record_work(player, worked,
                    peer.metrics().rollbacks.size() > rollbacks ? peer.metrics().rollbacks.back() : 0);
    }
}

// Plays every tick both players have taken keys for.
void Session::advance_reference() {
    while (reference_.tick < players_[0].newest_played &&
           reference_.tick < players_[1].newest_played) {
        const std::uint32_t tick = reference_.tick + 1;
        const sim::State before = reference_;
        reference_ = sim::step(reference_, {players_[0].played[tick], players_[1].played[tick]});
        judge_real_tick(before, reference_,
                        {players_[0].pressed_at[tick], players_[1].pressed_at[tick]});
    }
}

// The client tick a player pressed the keys shown at that tick. Screens of
// server methods already give client ticks; rollback screens give game ticks.
std::uint32_t Session::client_tick(int player, std::uint32_t shown_tick) const {
    if (!rollback()) {
        return shown_tick;
    }
    const Player& keys = players_[player];
    return shown_tick < keys.pressed_at.size() ? keys.pressed_at[shown_tick] : 0;
}

// A key change counts as seen once the screen shows a player as they were
// after the input of that tick or a later one, and that input is the one
// pressed: when an input came too late, the server played a copy of the
// previous one instead.
void Session::measure_delays(int viewer) {
    const Screen& screen = view(viewer);
    Player& player = players_[viewer];
    for (int shown = 0; shown < sim::kPlayerCount; ++shown) {
        const std::uint32_t tick = client_tick(shown, screen.input_ticks[shown]);
        if (tick != 0 && tick <= players_[shown].pressed.size() &&
            screen.inputs[shown] == players_[shown].pressed[tick - 1]) {
            player.seen[shown] = std::max(player.seen[shown], tick);
        }
    }
}

void Session::measure_screen(int viewer) {
    const int opponent = 1 - viewer;
    const Screen& now = view(viewer);
    Player& player = players_[viewer];
    const sim::State& before = player.last_screen.state;
    const sim::State& after = now.state;
    PlayerMetrics& metrics = player.metrics;

    // A new round puts the circle back at its start: not a jump. A round
    // taken back, when a hit was guessed wrong, is one.
    for (int shown = 0; shown < sim::kPlayerCount; ++shown) {
        const sim::Vec2 from = before.players[shown].position;
        const sim::Vec2 to = after.players[shown].position;
        const double moved = distance_in_pixels(from, to);
        const double limit = 2.0 * sim::kPlayerSpeed / sim::kUnitsPerPixel;
        const bool new_round = now.rounds[shown] > player.last_screen.rounds[shown];
        if (moved > limit && !new_round) {
            if (shown == viewer) {
                ++metrics.own_jumps;
            } else {
                ++metrics.opponent_jumps;
                metrics.opponent_jump_sizes.push_back(moved);
            }
        }
    }

    // No newer key of the opponent on this screen: a tick without news. Not
    // before the first one, which takes a whole trip, nor once the screen
    // shows the match over: no key comes after it.
    const std::uint32_t news = player.last_screen.input_ticks[opponent];
    if (news > 0 && now.input_ticks[opponent] == news && !sim::match_over(after)) {
        ++player.freeze_run;
        metrics.longest_freeze = std::max(metrics.longest_freeze, player.freeze_run);
    } else {
        player.freeze_run = 0;
    }

    // Whether this player is hidden from the opponent, as this screen shows.
    const bool hidden_before = sim::hidden(before.players[opponent].position,
                                      before.players[viewer].position, before.rules.arena);
    if (now.times_hit > player.last_times_hit) {
        metrics.hits_taken += now.times_hit - player.last_times_hit;
        // Only when the hit ends the round this screen showed this player in.
        // A rollback can also add a hit to a round already left on screen (a
        // trade found late): the frame before is then the next round's.
        const bool ends_round = now.own_round != player.last_screen.own_round;
        const bool behind_cover = hidden_before && ends_round;
        if (behind_cover) {
            ++metrics.hits_behind_cover;
            metrics.cover_ticks.push_back(player.hidden_ticks);
        }
        metrics.hit_taken_events.push_back({.tick = elapsed_ticks_,
                                            .round = before.round,
                                            .behind_cover = behind_cover,
                                            .hidden_ticks = behind_cover ? player.hidden_ticks : 0});
        double nearest = std::numeric_limits<double>::infinity();
        for (const sim::Bullet& bullet : before.bullets[opponent]) {
            if (bullet.active) {
                nearest = std::min(
                    nearest, distance_in_pixels(bullet.position, before.players[viewer].position));
            }
        }
        if (std::isinf(nearest)) {
            ++metrics.hits_without_bullet;
        } else {
            metrics.hit_gaps.push_back(nearest);
        }
    } else if (now.times_hit < player.last_times_hit) {
        metrics.undone_hits += player.last_times_hit - now.times_hit;
    }

    for (int slot = 0; slot < sim::kMaxBulletsPerPlayer; ++slot) {
        const sim::Bullet& old_bullet = before.bullets[opponent][slot];
        const sim::Bullet& bullet = after.bullets[opponent][slot];
        if (bullet.active && (!old_bullet.active || old_bullet.velocity != bullet.velocity)) {
            metrics.spawn_gaps.push_back(
                distance_in_pixels(bullet.position, after.players[opponent].position));
        }
    }

    // The first clear line of this round on this screen.
    if (duel_arena(after.rules.arena) && now.rounds[viewer] == now.rounds[opponent] &&
        player.sight_round != now.own_round &&
        sim::clear_line(after.players[viewer].position, after.players[opponent].position,
                        after.rules.arena)) {
        player.sight_round = now.own_round;
        metrics.sight_events.push_back({.round = now.own_round, .tick = elapsed_ticks_});
    }

    player.last_screen = now;
    player.last_times_hit = now.times_hit;
    player.hidden_ticks = sim::hidden(after.players[opponent].position, after.players[viewer].position,
                                 after.rules.arena)
                              ? player.hidden_ticks + 1
                              : 0;
}

void Session::record_frame(int viewer) {
    const sim::State& shown = view(viewer).state;
    players_[viewer].frames.push_back({.own = shown.players[viewer].position,
                                       .opponent = shown.players[1 - viewer].position,
                                       .round = shown.round});
}

void Session::judge_real_tick(const sim::State& before, const sim::State& after,
                              const std::array<std::uint32_t, sim::kPlayerCount>& client_ticks,
                              const sim::HitContext& context) {
    const sim::Arena arena = after.rules.arena;
    for (int shooter = 0; shooter < sim::kPlayerCount; ++shooter) {
        const sim::Shot& shot = after.shots[shooter];
        if (!shot.fired) {
            continue;
        }
        PlayerMetrics& metrics = players_[shooter].metrics;
        ++metrics.shots;
        metrics.shots_hit += shot.hit ? 1 : 0;
        // The frame on screen when the keys were pressed: the end of the tick
        // before, at index client_tick - 1.
        const std::vector<Frame>& frames = players_[shooter].frames;
        const std::uint32_t tick = client_ticks[shooter];
        if (tick == 0 || tick > frames.size() || frames[tick - 1].round != before.round) {
            ++metrics.shots_unjudged;
            continue;
        }
        const Frame& frame = frames[tick - 1];
        const bool seen = sim::ray_hits(frame.own, shot.aim, frame.opponent, arena);
        metrics.shots_seen_hit += seen ? 1 : 0;
        metrics.seen_refused += seen && !shot.hit ? 1 : 0;
        metrics.unseen_given += !seen && shot.hit ? 1 : 0;
        if (seen || shot.hit) {
            metrics.shot_events.push_back({.pressed_tick = tick,
                                           .judged_tick = elapsed_ticks_,
                                           .round = before.round,
                                           .seen = seen,
                                           .hit = shot.hit});
        }
        if (seen && !shot.hit) {
            const sim::Vec2 target =
                context.target[shooter].value_or(before.players[1 - shooter].position);
            const bool from_server = sim::ray_hits(shot.from, shot.aim, frame.opponent, arena);
            const bool at_server = sim::ray_hits(frame.own, shot.aim, target, arena);
            const RefusalCause cause = from_server && at_server ? kTogether
                                       : from_server             ? kTargetElsewhere
                                       : at_server               ? kShooterElsewhere
                                                                 : kBothElsewhere;
            ++metrics.refused_by_cause[cause];
        }
    }
    const bool first_sight = true_sights_.empty() || true_sights_.back().round != after.round;
    if (duel_arena(arena) && first_sight &&
        sim::clear_line(after.players[0].position, after.players[1].position, arena)) {
        true_sights_.push_back(
            {.round = after.round, .tick = rollback() ? after.tick : elapsed_ticks_});
    }
    if (after.round != before.round) {
        const int mover = sim::mover(arena, before.round);
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            PlayerMetrics& metrics = players_[player].metrics;
            const int role = player == mover ? 0 : 1;
            ++metrics.rounds[role];
            if (after.players[player].score > before.players[player].score) {
                ++metrics.rounds_won[role];
            }
        }
    }
}

void Session::send(net::Transport& endpoint, std::vector<std::uint8_t> bytes, char kind,
                   int from, int to, std::uint32_t first_tick, std::uint32_t last_tick) {
    Traffic& traffic = traffic_[from][to];
    ++traffic.packets;
    traffic.bytes += static_cast<std::int64_t>(bytes.size());
    traffic.largest = std::max(traffic.largest, static_cast<std::int64_t>(bytes.size()));
    if (trace_to_ >= trace_from_) {
        const std::uint32_t number = packets_sent_++;
        for (int shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::uint8_t>(number >> shift));
        }
        if (tracing()) {
            traced_packets_[number] = trace_.packets.size();
            trace_.packets.push_back({.kind = kind,
                                      .from = static_cast<std::uint8_t>(from),
                                      .to = static_cast<std::uint8_t>(to),
                                      .sent_tick = elapsed_ticks_,
                                      .first_tick = first_tick,
                                      .last_tick = last_tick,
                                      .received_ticks = {}});
        }
    }
    endpoint.send(bytes);
}

std::span<const std::uint8_t> Session::arrived(const net::Packet& packet) {
    const std::span<const std::uint8_t> bytes(packet);
    if (trace_to_ < trace_from_ || bytes.size() < 4) {
        return bytes;
    }
    std::uint32_t number = 0;
    for (int i = 0; i < 4; ++i) {
        number |= std::uint32_t{bytes[bytes.size() - 4 + i]} << (8 * i);
    }
    if (const auto found = traced_packets_.find(number); found != traced_packets_.end()) {
        trace_.packets[found->second].received_ticks.push_back(elapsed_ticks_);
    }
    return bytes.first(bytes.size() - 4);
}

void Session::trace_screen(int viewer) {
    const sim::State& shown = view(viewer).state;
    const int opponent = 1 - viewer;
    trace_.screens.push_back(
        {.tick = elapsed_ticks_,
         .player = static_cast<std::uint8_t>(viewer),
         .rounds = rounds_played(shown),
         .hidden = sim::hidden(shown.players[opponent].position, shown.players[viewer].position,
                               shown.rules.arena)});
}

}  // namespace methods
