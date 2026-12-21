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
      delay_(static_cast<std::uint32_t>(std::clamp(settings.input_delay_ticks, 0, 60))),
      own_(sim::kMatchTicks + 1),
      received_(sim::kMatchTicks + 1),
      known_(sim::kMatchTicks + 1),
      used_(sim::kMatchTicks + 1),
      // The inputs of the first ticks are empty on both machines: known.
      contiguous_(std::min(delay_, sim::kMatchTicks)),
      newest_received_(contiguous_),
      state_(sim::initial_state(settings.rules)) {
    settings_.rollback_limit = std::clamp(settings.rollback_limit, 1, kMaxRollbackLimit);
    for (std::uint32_t tick = 1; tick <= contiguous_; ++tick) {
        known_[tick] = 1;
    }
    states_[0] = state_;
}

std::uint32_t RollbackPeer::newest_input_tick() const {
    return std::min(frame_ + delay_, sim::kMatchTicks);
}

// How many ticks this peer's inputs are ahead of the opponent's it has
// received. Both peers see the other's inputs one trip late, so on a
// symmetric network, when both run at the same time, both advantages are
// equal. If one is ahead of the other by N ticks, its advantage is 2N more.
int RollbackPeer::advantage() const {
    return static_cast<int>(newest_input_tick()) - static_cast<int>(newest_received_);
}

std::optional<protocol::PeerMessage> RollbackPeer::begin_tick(sim::PlayerInput pressed) {
    took_keys_ = false;
    ++ticks_;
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
            if (frame_ + delay_ <= sim::kMatchTicks) {
                own_[frame_ + delay_] = pressed;
            }
            took_keys_ = true;
        }
    }

    const std::uint32_t newest = newest_input_tick();
    if (newest == 0) {
        return std::nullopt;
    }
    protocol::PeerMessage message;
    message.tick = newest;
    message.count = static_cast<std::uint8_t>(std::min<std::uint32_t>(newest, protocol::kInputHistory));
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
    screen.input_ticks[player_] = own_tick > delay_ ? own_tick : 0;
    screen.inputs[player_] = own_[own_tick];
    const std::uint32_t opponent_tick = std::min(contiguous_, state_.tick);
    screen.input_ticks[opponent_] = opponent_tick > delay_ ? opponent_tick : 0;
    screen.inputs[opponent_] = received_[opponent_tick];
    screen.times_hit = state_.players[opponent_].score;
    screen.rounds.fill(rounds_played(state_));
    screen.own_round = state_.round;
    screen_ = screen;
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
