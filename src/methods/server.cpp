#include "methods/server.hpp"

#include <algorithm>

namespace methods {

Server::Server(int buffer_ticks, sim::Rules rules, HitRule hit_rule, int rewind_limit_ticks,
               ClaimRule claim, int rewind_threshold_ticks, Pace pace)
    : buffer_ticks_(buffer_ticks),
      hit_rule_(hit_rule),
      rewind_limit_ticks_(rewind_limit_ticks),
      claim_(claim),
      rewind_threshold_ticks_(rewind_threshold_ticks),
      pace_(pace),
      state_(sim::initial_state(rules)) {
    history_[0] = state_;
}

void Server::receive(int player, const protocol::InputMessage& message) {
    Queue& queue = queues_[player];
    const std::int64_t newest = message.tick;
    if (!queue.next) {
        // The first input received sets the pace for the whole match: the
        // newest input it holds will be played buffer_ticks from now.
        queue.next = newest - buffer_ticks_;
    }
    if (pace_ == Pace::kFollow) {
        queue.lead = std::min(queue.lead, newest - *queue.next);
        if (newest > queue.newest) {
            queue.newest = newest;
            queue.hold_run = 0;  // The keys still come: the queue may wait for them.
        }
    }
    // The round trip. Each state is measured once, from the first keys that
    // say it arrived: a copy or a late packet would measure it again, later,
    // and after a lost state the client keeps sending back an older one.
    if (message.server_tick > queue.echoed && message.server_tick <= state_.tick) {
        queue.echoed = message.server_tick;
        const int sample = static_cast<int>(state_.tick - message.server_tick);
        queue.samples[queue.sample_count % kRoundTripSamples] = sample;
        ++queue.sample_count;
        queue.metrics.round_trips.push_back(sample);
    }
    for (int i = 0; i < message.count; ++i) {
        const std::int64_t tick = newest - i;
        // Already played or replaced: too late. try_emplace ignores duplicates.
        if (tick >= *queue.next && tick < *queue.next + kMaxAhead) {
            queue.waiting.try_emplace(
                tick, Waiting{message.inputs[i], message.view_ticks[i], message.claims[i]});
        }
    }
}

sim::PlayerInput Server::take(int player) {
    Queue& queue = queues_[player];
    if (!queue.next) {
        return {};  // Nothing received yet: the player stands still.
    }
    if (pace_ == Pace::kFollow) {
        look_at_pace(queue);
        if (*queue.next >= 1) {
            auto found = queue.waiting.find(*queue.next);
            if (found == queue.waiting.end() && queue.waiting.empty() &&
                queue.hold_run < kMaxHoldRun) {
                // Nothing of this key or after it: the stream is late. Wait
                // a tick; the client sees its last key played again.
                ++queue.hold_run;
                ++queue.metrics.pace_holds;
                queue.played_claim = {};
                return inputs_[player];
            }
            if (found != queue.waiting.end()) {
                queue.hold_run = 0;
            }
            if (queue.skip_wanted && found != queue.waiting.end() &&
                found->second.input == queue.taken_input && !found->second.claim.hit &&
                queue.waiting.contains(*queue.next + 1)) {
                // A repeat of the keys before it: skipping it loses nothing.
                queue.waiting.erase(found);
                ++*queue.next;
                ++queue.metrics.pace_skips;
                queue.skip_wanted = false;
            }
        }
    }
    const std::int64_t tick = (*queue.next)++;
    if (tick < 1) {
        return {};  // Waiting for the buffer to fill.
    }
    queue.played = static_cast<std::uint32_t>(tick);
    const auto found = queue.waiting.find(tick);
    if (found == queue.waiting.end()) {
        // Not here in time. Keys are held for many ticks, so the previous
        // input is the best guess. The client learns from the state it gets
        // back that this tick was played with it. The view tick stays too.
        // A claim, though, was about the input it stood for: none.
        ++queue.metrics.missing_inputs;
        queue.played_claim = {};
        return inputs_[player];
    }
    const Waiting taken = found->second;
    queue.waiting.erase(found);
    queue.taken_input = taken.input;
    queue.played_view = taken.view_tick;
    queue.played_claim = taken.claim;
    return taken.input;
}

void Server::look_at_pace(Queue& queue) const {
    if (++queue.ticks_since_look < kPaceCheckTicks) {
        return;
    }
    queue.ticks_since_look = 0;
    if (!queue.skip_wanted && queue.lead != kNoLead && queue.lead > buffer_ticks_) {
        if (++queue.ahead_looks >= 2) {
            queue.skip_wanted = true;
            queue.ahead_looks = 0;
        }
    } else {
        queue.ahead_looks = 0;
    }
    queue.lead = kNoLead;
}

std::optional<int> Server::round_trip(int player) const {
    const Queue& queue = queues_[player];
    const int count = std::min(queue.sample_count, kRoundTripSamples);
    if (count == 0) {
        return std::nullopt;
    }
    std::array<int, kRoundTripSamples> sorted = queue.samples;
    std::sort(sorted.begin(), sorted.begin() + count);
    return sorted[count / 2];
}

const sim::State* Server::kept(std::uint32_t tick) const {
    const sim::State& state = history_[tick % kKeptStates];
    return state.tick == tick && tick <= state_.tick ? &state : nullptr;
}

sim::HitContext Server::rewind(sim::Inputs& inputs,
                               std::array<bool, sim::kPlayerCount> compensated) {
    sim::HitContext context;
    std::array<bool, sim::kPlayerCount> stale{};
    bool any_stale = false;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        const std::uint32_t view = queues_[player].played_view;
        if (!compensated[player] || (inputs[player].buttons & sim::kFire) == 0 || view == 0) {
            continue;  // Not compensated, no shot, or no screen yet: the present.
        }
        if (view < round_start_) {
            stale[player] = true;
            any_stale = true;
            continue;
        }
        const std::int64_t depth = std::int64_t{state_.tick} - view;
        const sim::State* seen = kept(view);
        // At depth 0 the past is the present.
        if (seen != nullptr && depth > 0 && depth <= rewind_limit_ticks_) {
            const sim::Vec2 past = seen->players[1 - player].position;
            if (hit_rule_ == HitRule::kPerShot && hidden_on_target_screen(player, inputs)) {
                // The present decides. Counted if that changes the verdict,
                // and once the shot is known to leave.
                const sim::Player& shooter = state_.players[player];
                const sim::Vec2 aim = sim::aim_of(shooter, inputs[player]);
                const sim::Arena arena = state_.rules.arena;
                cover_refused_[player] =
                    sim::ray_hits(shooter.position, aim, past, arena) &&
                    !sim::ray_hits(shooter.position, aim, state_.players[1 - player].position, arena);
                continue;
            }
            context.target[player] = past;
        }
    }
    if (any_stale) {
        drop_stale(inputs, stale, context);
    }
    return context;
}

bool Server::hidden_on_target_screen(int shooter, const sim::Inputs& inputs) const {
    const int target = 1 - shooter;
    const Queue& queue = queues_[target];
    // The target's own circle is predicted: on their screen it is where the
    // state lands once this tick and the inputs received from them but not
    // played yet are played, in order, up to the first missing one. The
    // shooter's input is held, and no one fires: only the places matter.
    sim::Inputs held = inputs;
    for (sim::PlayerInput& input : held) {
        input.buttons &= static_cast<std::uint8_t>(~sim::kFire);
    }
    sim::State ahead = sim::step(state_, held);
    std::uint32_t view = queue.played_view;
    if (queue.next) {
        for (auto found = queue.waiting.find(*queue.next); found != queue.waiting.end();
             found = queue.waiting.find(found->first + 1)) {
            held[target] = found->second.input;
            held[target].buttons &= static_cast<std::uint8_t>(~sim::kFire);
            view = found->second.view_tick;
            ahead = sim::step(ahead, held);
        }
    }
    // The shooter is shown in the past: where the server had them at the
    // view tick of the newest of those inputs, if kept and of this round.
    const sim::State* seen = view >= round_start_ ? kept(view) : nullptr;
    const sim::Vec2 from =
        seen != nullptr ? seen->players[shooter].position : state_.players[shooter].position;
    return sim::hidden(from, ahead.players[target].position, state_.rules.arena);
}

void Server::drop_stale(sim::Inputs& inputs, const std::array<bool, sim::kPlayerCount>& stale,
                        const sim::HitContext& context) {
    // Only a shot that would really leave is dropped, not a button held
    // during the cooldown: play the tick once to see.
    const sim::State probe = sim::step(state_, inputs, context);
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        if (!stale[player]) {
            continue;
        }
        inputs[player].buttons &= static_cast<std::uint8_t>(~sim::kFire);
        Queue& queue = queues_[player];
        if (probe.shots[player].fired &&
            (!queue.last_dropped ||
             probe.tick - *queue.last_dropped >= sim::kFireCooldownTicks)) {
            ++queue.metrics.dropped_shots;
            queue.last_dropped = probe.tick;
        }
    }
}

std::optional<ClaimRefusal> Server::check(int player, const protocol::Claim& claim,
                                          std::uint32_t view, const sim::Player& shooter,
                                          sim::PlayerInput input) {
    const sim::State* seen = kept(view);
    if (seen == nullptr || std::int64_t{state_.tick} - view > claim_.limit_ticks) {
        return kTooOld;
    }
    const sim::Vec2 past = seen->players[1 - player].position;
    const std::int64_t dx = std::int64_t{claim.target.x} - past.x;
    const std::int64_t dy = std::int64_t{claim.target.y} - past.y;
    const std::int64_t squared = dx * dx + dy * dy;
    // Rounded up to the next whole pixel: a gap of 0 means exactly there.
    std::int64_t pixels = 0;
    while (pixels * pixels * sim::kUnitsPerPixel * sim::kUnitsPerPixel < squared) {
        ++pixels;
    }
    queues_[player].metrics.claim_gaps.push_back(static_cast<int>(pixels));
    const std::int64_t tolerance = std::int64_t{claim_.tolerance_px} * sim::kUnitsPerPixel;
    if (squared > tolerance * tolerance) {
        return kTooFar;
    }
    if (!sim::ray_hits(shooter.position, sim::aim_of(shooter, input), claim.target,
                       state_.rules.arena)) {
        return kBlocked;
    }
    return std::nullopt;
}

sim::HitContext Server::claims(sim::Inputs& inputs) {
    sim::HitContext context;
    std::array<bool, sim::kPlayerCount> stale{};
    bool any_stale = false;
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        if ((inputs[player].buttons & sim::kFire) == 0) {
            continue;
        }
        Queue& queue = queues_[player];
        const protocol::Claim& claim = queue.played_claim;
        const std::uint32_t view = queue.played_view;
        if (view != 0 && view < round_start_) {
            // Pressed before the shooter learnt the round was over: dropped,
            // unless it is a hit claimed within the trade window by the player
            // who lost that round. Then it is checked against the shooter's
            // last place in that round.
            stale[player] = true;
            any_stale = true;
            const sim::State* last = kept(round_start_ - 1);
            const sim::State* first = kept(round_start_);
            const bool lost = last != nullptr && first != nullptr &&
                              first->players[player].score == last->players[player].score;
            if (claim.hit && lost && queue.traded_round != state_.round &&
                std::int64_t{state_.tick} - round_start_ <= claim_.trade_window_ticks) {
                const std::optional<ClaimRefusal> refused =
                    check(player, claim, view, last->players[player], inputs[player]);
                if (refused) {
                    ++queue.metrics.claims_refused[*refused];
                } else {
                    traded_[player] = true;
                    queue.traded_round = state_.round;
                    ++queue.metrics.trades;
                }
            }
            continue;
        }
        if (!claim.hit) {
            context.miss[player] = true;  // The shooter's screen showed a miss.
            continue;
        }
        if (const std::optional<ClaimRefusal> refused =
                check(player, claim, view, state_.players[player], inputs[player])) {
            ++queue.metrics.claims_refused[*refused];
            context.miss[player] = true;
            continue;
        }
        context.target[player] = claim.target;
    }
    if (any_stale) {
        drop_stale(inputs, stale, context);
    }
    return context;
}

protocol::StateMessage Server::tick() {
    rewound_ = {};
    context_ = {};
    if (!sim::match_over(state_)) {
        sim::Inputs inputs;
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            inputs[player] = take(player);
        }
        sim::HitContext context;
        traded_ = {};
        cover_refused_ = {};
        if (state_.rules.weapon == sim::Weapon::kHitscan) {
            if (hit_rule_ == HitRule::kRewind || hit_rule_ == HitRule::kPerShot) {
                context = rewind(inputs);
            } else if (hit_rule_ == HitRule::kThreshold) {
                // Decided per player from their round trip, not per shot
                // from its depth. Before any measure: not compensated.
                std::array<bool, sim::kPlayerCount> compensated{};
                for (int player = 0; player < sim::kPlayerCount; ++player) {
                    const std::optional<int> measured = round_trip(player);
                    compensated[player] = measured && *measured <= rewind_threshold_ticks_;
                }
                context = rewind(inputs, compensated);
            } else if (hit_rule_ == HitRule::kClaim) {
                context = claims(inputs);
            }
        }
        inputs_ = inputs;
        const sim::State before = state_;
        state_ = sim::step(state_, inputs_, context);
        context_ = context;
        // A trade scores the dead shooter, and starts no new round.
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            if (traded_[player]) {
                ++state_.players[player].score;
            }
        }
        for (int player = 0; player < sim::kPlayerCount; ++player) {
            if (state_.shots[player].fired && cover_refused_[player]) {
                ++queues_[player].metrics.shots_cover_refused;
            }
            if (state_.shots[player].fired && context.target[player]) {
                rewound_[player] = static_cast<int>(before.tick - queues_[player].played_view);
            }
        }
        if (state_.round != before.round) {
            round_start_ = state_.tick;
        }
        history_[state_.tick % kKeptStates] = state_;
    }
    // Sent even after the end, so that both screens get the last state.
    protocol::StateMessage message{.state = state_, .inputs = inputs_};
    for (int player = 0; player < sim::kPlayerCount; ++player) {
        message.input_ticks[player] = queues_[player].played;
    }
    return message;
}

}  // namespace methods
