#include "methods/rollback.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace methods {

namespace {

double distance_in_pixels(sim::Vec2 a, sim::Vec2 b) {
    const double dx = static_cast<double>(a.x) - static_cast<double>(b.x);
    const double dy = static_cast<double>(a.y) - static_cast<double>(b.y);
    return std::sqrt(dx * dx + dy * dy) / sim::kUnitsPerPixel;
}

}  // namespace

RollbackPeer::RollbackPeer(int player, const Settings& settings)
    : player_(player),
      opponent_(1 - player),
      settings_(settings),
      adaptive_(settings.method == Method::kAdaptive),
      first_delay_(static_cast<std::uint32_t>(std::clamp(settings.input_delay_ticks, 0, 60))),
      delay_(first_delay_),
      own_(sim::kMatchTicks + 1),
      received_(sim::kMatchTicks + 1),
      known_(sim::kMatchTicks + 1),
      used_(sim::kMatchTicks + 1),
      // The inputs of the first ticks are empty on both machines: known.
      contiguous_(std::min(delay_, sim::kMatchTicks)),
      newest_received_(contiguous_),
      own_newest_(first_delay_),
      state_(sim::initial_state(settings.rules)) {
    settings_.rollback_limit = std::clamp(settings.rollback_limit, 1, kMaxRollbackLimit);
    for (std::uint32_t tick = 1; tick <= contiguous_; ++tick) {
        known_[tick] = 1;
    }
    states_[0] = state_;
    if (adaptive_) {
        sent_at_.resize(sim::kMatchTicks + 1);
    }
    shown_opponent_ = state_.players[opponent_].position;
}

std::uint32_t RollbackPeer::newest_input_tick() const {
    return std::min(own_newest_, sim::kMatchTicks);
}

std::optional<int> RollbackPeer::round_trip() const {
    const int count = std::min(trip_count_, kRoundTripSamples);
    if (count == 0) {
        return std::nullopt;
    }
    std::array<int, kRoundTripSamples> sorted = trips_;
    std::sort(sorted.begin(), sorted.begin() + count);
    return sorted[count / 2];
}

// The other peer says in each message up to which tick it has all this peer's
// inputs (ack). The first time it names a tick, the time since that input was
// first sent is a round trip: one way, then a tick for the answer to leave
// (one on a perfect network), then the way back.
void RollbackPeer::measure_round_trip(std::uint32_t ack) {
    if (ack > sim::kMatchTicks || sent_at_[ack] == 0) {
        return;
    }
    const int trip = static_cast<int>(ticks_ - sent_at_[ack]);
    trips_[trip_count_ % kRoundTripSamples] = trip;
    ++trip_count_;
    metrics_.round_trips.push_back(trip);
}

// The delay that leaves guess_budget_ticks of the other peer's keys to guess:
// its keys take one way to arrive. Changed only where the change is invisible:
// - With instant shots, at a round start, while the keys of every tick it
//   touches are ignored (the freeze), once per round. Raising the delay by n
//   repeats the last keys for n ticks; lowering it drops the keys pressed in
//   the next n ticks, as the ticks they would go to already have keys. No
//   tick is ever given other keys than the ones it first had, so both peers
//   still play the same inputs.
// - With slow bullets there is no freeze: chosen once, after one second, or
//   every second with Adapt::kFollow (see follow_delay). Raising happens at
//   once (the repeated keys lose nothing). Lowering goes one tick at a time,
//   each at a tick whose keys repeat the last ones taken (see begin_tick):
//   the dropped keys are a copy of keys that are played.
void RollbackPeer::adapt_delay() {
    const std::optional<int> trip = round_trip();
    if (!trip) {
        return;
    }
    const int one_way = std::max(*trip - 1, 0) / 2;
    const int wanted = std::clamp(one_way - settings_.guess_budget_ticks, 0, kMaxAdaptiveDelay);
    const int now = static_cast<int>(delay_);
    if (settings_.rules.weapon == sim::Weapon::kHitscan) {
        if (wanted == now || changed_round_ == state_.round) {
            return;
        }
        // The next ticks whose keys are ignored: while the cooldown stays
        // above kFireCooldownTicks, the player can neither move nor fire.
        const int frozen = state_.players[player_].cooldown - sim::kFireCooldownTicks - 1;
        // The last tick touched: by the repeats when raising, by the dropped
        // keys when lowering.
        const int touched = wanted > now ? wanted : 2 * now - wanted;
        if (frozen < touched) {
            return;
        }
    } else if (settings_.adapt == Adapt::kFollow) {
        follow_delay(wanted);
        return;
    } else {
        if (frame_ != sim::kTicksPerSecond || changed_round_ >= 0) {
            return;
        }
        changed_round_ = state_.round;
        if (wanted < now) {
            lowering_to_ = wanted;
        }
        if (wanted <= now) {
            return;
        }
    }
    changed_round_ = state_.round;
    delay_ = static_cast<std::uint32_t>(wanted);
    metrics_.delay_changes.push_back({.frame = frame_, .from = now, .to = wanted});
}

// Slow bullets, Adapt::kFollow: a look every second of frames. The first
// look, after one second, acts at once, as with kOnce. After it, the delay
// changes only when two looks in a row want the same one, so that jitter and
// a few late measures do not make it flap: about two seconds after the round
// trip changes, once the measures (the last 16) have followed. A new wanted
// delay replaces a lowering under way; one at the delay now stops it.
void RollbackPeer::follow_delay(int wanted) {
    if (frame_ == 0 || frame_ % sim::kTicksPerSecond != 0 || frame_ == looked_frame_) {
        return;
    }
    looked_frame_ = frame_;
    const bool first = last_wanted_ < 0;
    const bool steady = wanted == last_wanted_;
    last_wanted_ = wanted;
    if (!first && !steady) {
        return;
    }
    const int now = static_cast<int>(delay_);
    if (wanted > now) {
        lowering_to_ = -1;
        delay_ = static_cast<std::uint32_t>(wanted);
        metrics_.delay_changes.push_back({.frame = frame_, .from = now, .to = wanted});
    } else {
        lowering_to_ = wanted < now ? wanted : -1;
    }
}

// How many ticks this peer's inputs are ahead of the opponent's it has
// received. Both peers see the other's inputs one trip late, so on a
// symmetric network, when both run at the same time, both advantages are
// equal. If one is ahead of the other by N ticks, its advantage is 2N more.
//
// The input delays add to it: N more ticks of delay than the other peer is 2N
// more. Each delay is counted from the first one, which both share, so that
// peers with different delays still end up level.
int RollbackPeer::advantage() const {
    return static_cast<int>(newest_input_tick()) - static_cast<int>(newest_received_) -
           2 * (static_cast<int>(delay_) - static_cast<int>(first_delay_));
}

std::optional<protocol::PeerMessage> RollbackPeer::begin_tick(sim::PlayerInput pressed) {
    took_keys_ = false;
    ++ticks_;
    if (adaptive_) {
        adapt_delay();
    }
    // Every second, compare the advantages, averaged over that second so that
    // jitter and losses do not count: wait half the difference, so that both
    // end up level. Checking seldom lets the effect of a wait reach the other
    // peer and come back before the next check.
    if (heard_) {
        advantage_gap_sum_ += advantage() - opponent_advantage_;
    }
    if (ticks_ % kSyncInterval == 0) {
        const int ahead = advantage_gap_sum_ / static_cast<int>(kSyncInterval) / 2;
        if (settings_.time_sync && waits_left_ == 0) {
            waits_left_ = std::max(ahead, 0);
        }
        advantage_gap_sum_ = 0;
    }
    if (frame_ < sim::kMatchTicks) {
        const std::uint32_t next = frame_ + 1;
        if (next > contiguous_ &&
            next - contiguous_ > static_cast<std::uint32_t>(settings_.rollback_limit)) {
            ++metrics_.limit_waits;
        } else if (waits_left_ > 0) {
            --waits_left_;
            ++metrics_.sync_waits;
        } else {
            frame_ = next;
            // Lowering by one with slow bullets: the keys pressed now would
            // go to own_newest_, which already holds the last keys taken, so
            // only when they are the same (see adapt_delay).
            if (lowering_to_ >= 0 && own_newest_ <= sim::kMatchTicks &&
                pressed == own_[own_newest_]) {
                const int now = static_cast<int>(delay_);
                --delay_;
                metrics_.delay_changes.push_back({.frame = frame_, .from = now, .to = now - 1});
                if (static_cast<int>(delay_) == lowering_to_) {
                    lowering_to_ = -1;
                }
            }
            // Only after a delay change can the tick be another than the one
            // after own_newest_: see adapt_delay.
            const std::uint32_t target = frame_ + delay_;
            if (target > own_newest_) {
                for (std::uint32_t tick = own_newest_ + 1; tick < target && tick <= sim::kMatchTicks;
                     ++tick) {
                    own_[tick] = own_[own_newest_];
                }
                if (target <= sim::kMatchTicks) {
                    own_[target] = pressed;
                }
                own_newest_ = target;
            }
            took_keys_ = true;
        }
    }

    const std::uint32_t newest = newest_input_tick();
    if (newest == 0) {
        return std::nullopt;
    }
    if (adaptive_) {
        for (std::uint32_t tick = newest; tick > first_delay_ && sent_at_[tick] == 0; --tick) {
            sent_at_[tick] = ticks_;
        }
    }
    protocol::PeerMessage message;
    message.tick = newest;
    const int history = std::clamp(settings_.input_history_ticks, 1, protocol::kInputHistory);
    message.count = static_cast<std::uint8_t>(
        std::min<std::uint32_t>(newest, static_cast<std::uint32_t>(history)));
    for (std::uint32_t i = 0; i < message.count; ++i) {
        message.inputs[i] = own_[newest - i];
    }
    // What the opponent may lack between what it said it has and the inputs
    // above: sent again. Most of it is usually still on its way; the copies
    // are ignored on arrival.
    message.ack = contiguous_;
    const std::uint32_t oldest_sent = newest - message.count + 1;
    if (opponent_ack_ + 1 < oldest_sent) {
        message.resend_tick = opponent_ack_ + 1;
        message.resend_count = static_cast<std::uint8_t>(std::min<std::uint32_t>(
            oldest_sent - message.resend_tick, protocol::kResendLimit));
        for (std::uint32_t i = 0; i < message.resend_count; ++i) {
            message.resent[i] = own_[message.resend_tick + i];
        }
    }
    message.advantage = static_cast<std::int8_t>(std::clamp(advantage(), -127, 127));
    if (confirmed_ > 0) {
        message.hash_tick = confirmed_;
        message.hash = hashes_[confirmed_ - 1];
    }
    return message;
}

void RollbackPeer::end_tick(std::span<const protocol::PeerMessage> received) {
    std::optional<std::uint32_t> first_wrong;
    for (const protocol::PeerMessage& message : received) {
        if (const auto wrong = store(message)) {
            first_wrong = std::min(first_wrong.value_or(*wrong), *wrong);
        }
    }
    if (first_wrong) {
        const sim::Vec2 before = state_.players[player_].position;
        metrics_.rollbacks.push_back(static_cast<int>(state_.tick - *first_wrong + 1));
        play_again_from(*first_wrong);
        corrected_ = true;
        const sim::Vec2 after = state_.players[player_].position;
        if (before != after) {
            metrics_.corrections.push_back(distance_in_pixels(before, after));
        }
    }
    if (took_keys_) {
        play(state_.tick + 1);
    }
    confirm();
    compose();
}

std::optional<std::uint32_t> RollbackPeer::store(const protocol::PeerMessage& message) {
    heard_ = true;
    // Packets can come out of order: the advantage of the newest one counts.
    if (message.tick >= opponent_advantage_tick_) {
        opponent_advantage_tick_ = message.tick;
        opponent_advantage_ = message.advantage;
    }
    if (message.hash_tick != 0) {
        compare_hash(message.hash_tick, message.hash);
    }

    if (adaptive_ && message.ack > opponent_ack_) {
        measure_round_trip(message.ack);
    }
    opponent_ack_ = std::max(opponent_ack_, message.ack);

    std::optional<std::uint32_t> first_wrong;
    const auto keep = [&](std::uint32_t tick, sim::PlayerInput input) {
        if (tick > sim::kMatchTicks || known_[tick] != 0) {
            return;
        }
        known_[tick] = 1;
        received_[tick] = input;
        newest_received_ = std::max(newest_received_, tick);
        if (tick <= state_.tick && used_[tick] != received_[tick]) {
            first_wrong = std::min(first_wrong.value_or(tick), tick);
        }
    };
    for (std::uint32_t i = 0; i < message.count; ++i) {
        keep(message.tick - i, message.inputs[i]);
    }
    for (std::uint32_t i = 0; i < message.resend_count; ++i) {
        keep(message.resend_tick + i, message.resent[i]);
    }
    while (contiguous_ < sim::kMatchTicks && known_[contiguous_ + 1] != 0) {
        ++contiguous_;
    }
    return first_wrong;
}

void RollbackPeer::compare_hash(std::uint32_t tick, std::uint64_t hash) {
    if (tick > sim::kMatchTicks) {
        return;
    }
    if (tick > confirmed_) {
        pending_hashes_.try_emplace(tick, hash);
        return;
    }
    if (hashes_[tick - 1] != hash) {
        desync_ = std::min(desync_.value_or(tick), tick);
    }
}

// The keys received for that tick, or the guess: the opponent still holds the
// last keys of the unbroken run received.
sim::PlayerInput RollbackPeer::opponent_input(std::uint32_t tick) const {
    return known_[tick] != 0 ? received_[tick] : received_[contiguous_];
}

void RollbackPeer::play(std::uint32_t tick) {
    assert(tick == state_.tick + 1);
    sim::Inputs inputs;
    inputs[player_] = own_[tick];
    inputs[opponent_] = opponent_input(tick);
    used_[tick] = inputs[opponent_];
    state_ = sim::step(state_, inputs);
    states_[tick % kKeptStates] = state_;
}

// Goes back to the state before that tick and plays every tick again up to
// the present. A tick can only be wrong if it was played with a guess, so it
// is at most rollback_limit ticks back: its state is still kept.
void RollbackPeer::play_again_from(std::uint32_t tick) {
    const std::uint32_t present = state_.tick;
    assert(tick >= 1 && present - tick + 1 < kKeptStates);
    state_ = states_[(tick - 1) % kKeptStates];
    while (state_.tick < present) {
        play(state_.tick + 1);
    }
}

void RollbackPeer::confirm() {
    const std::uint32_t newest = std::min(contiguous_, state_.tick);
    while (confirmed_ < newest) {
        ++confirmed_;
        hashes_.push_back(sim::hash_state(states_[confirmed_ % kKeptStates]));
        const auto pending = pending_hashes_.find(confirmed_);
        if (pending != pending_hashes_.end()) {
            compare_hash(pending->first, pending->second);
            pending_hashes_.erase(pending);
        }
    }
}

void RollbackPeer::compose() {
    Screen screen{.state = state_, .opponent_tick = state_.tick};
    // Game ticks, not client ticks: the session knows when each key was
    // pressed. Ticks up to the input delay hold no key pressed.
    const std::uint32_t own_tick = state_.tick;
    screen.input_ticks[player_] = own_tick > first_delay_ ? own_tick : 0;
    screen.inputs[player_] = own_[own_tick];
    const std::uint32_t opponent_tick = std::min(contiguous_, state_.tick);
    screen.input_ticks[opponent_] = opponent_tick > first_delay_ ? opponent_tick : 0;
    screen.inputs[opponent_] = received_[opponent_tick];
    screen.times_hit = state_.players[opponent_].score;
    screen.rounds.fill(rounds_played(state_));
    screen.own_round = state_.round;
    if (adaptive_ && settings_.smooth_ticks > 0) {
        glide(screen.state);
    }
    corrected_ = false;
    screen_ = screen;
}

// When a rollback moves the opponent on screen by more than a step, the screen
// starts from where it showed them and closes the gap over smooth_ticks:
// after k of them, the opponent is shown at the game's place plus
// (smooth_ticks - k) / smooth_ticks of the gap. They keep moving as in the
// game meanwhile. A new round puts them back at their start at once, and so
// does a round taken back (a hit guessed wrong): gliding from the start to
// their place drew them running across the arena, up to 250 px off. Only the
// screen changes: the game, its hashes and the hits stay the peer's own.
void RollbackPeer::glide(sim::State& shown) {
    const int smooth = settings_.smooth_ticks;
    sim::Vec2& opponent = shown.players[opponent_].position;
    const sim::Vec2 actual = opponent;
    const int rounds = rounds_played(state_);
    const auto offset = [&](int tick) {
        const auto part = [&](std::int32_t gap) {
            return static_cast<std::int32_t>(std::int64_t{gap} * (smooth - tick) / smooth);
        };
        return sim::Vec2{actual.x + part(glide_from_.x), actual.y + part(glide_from_.y)};
    };
    if (rounds != shown_rounds_) {
        glide_tick_ = 0;
    } else {
        if (glide_tick_ > 0) {
            glide_tick_ = glide_tick_ + 1 < smooth ? glide_tick_ + 1 : 0;
        }
        const sim::Vec2 would_show = glide_tick_ > 0 ? offset(glide_tick_) : actual;
        const std::int64_t dx = would_show.x - shown_opponent_.x;
        const std::int64_t dy = would_show.y - shown_opponent_.y;
        const std::int64_t step = sim::kPlayerSpeed;
        if (corrected_ && dx * dx + dy * dy > step * step && smooth > 1) {
            glide_from_ = {shown_opponent_.x - actual.x, shown_opponent_.y - actual.y};
            glide_tick_ = 1;
        }
    }
    if (glide_tick_ > 0) {
        opponent = offset(glide_tick_);
        metrics_.glide_offsets.push_back(distance_in_pixels(opponent, actual));
    }
    shown_opponent_ = opponent;
    shown_rounds_ = rounds;
}

void RollbackPeer::inject_desync_for_test() {
    sim::State& base = states_[confirmed_ % kKeptStates];
    // The score never goes down: the difference stays to the end.
    ++base.players[player_].score;
    play_again_from(confirmed_ + 1);
}

void RollbackPeer::replay_for_benchmark(int ticks) {
    assert(ticks >= 1 && static_cast<std::uint32_t>(ticks) <= state_.tick);
    play_again_from(state_.tick - static_cast<std::uint32_t>(ticks) + 1);
}

}  // namespace methods
