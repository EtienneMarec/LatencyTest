#include "net/impairment.hpp"

#include <algorithm>

namespace net {

namespace {

bool happens(util::Random& random, int percent) {
    return random.below(100) < percent;
}

constexpr int kMillion = 1'000'000;

// The second generator's seed: a fixed change of the first one's, so that the
// two never draw the same numbers.
constexpr std::uint64_t kExtraSeed = 0x6A09E667F3BCC909U;
constexpr std::uint64_t kStallSeed = 0xBB67AE8584CAA73BU;

// Uniform between -jitter and +jitter.
Time draw_jitter(util::Random& random, Time jitter) {
    return Time{random.below(static_cast<int>(2 * jitter.count() + 1))} - jitter;
}

}  // namespace

Impairment::Impairment(const Conditions& conditions, std::uint64_t seed)
    : conditions_(conditions),
      random_(seed),
      extra_random_(seed ^ kExtraSeed),
      stall_random_(seed ^ kStallSeed) {
    if (stalls()) {
        stall_start_ = draw_stall_gap();
    }
    // Two states, good and bad. A bad stretch ends with chance 1 / burst at
    // each packet, so it lasts `burst` packets on average. In the long run the
    // share of packets in the bad state is start / (start + end); setting it
    // to loss gives start = end * loss / (1 - loss).
    const std::int64_t burst = std::max(conditions.burst_packets, 1);
    const std::int64_t loss = std::clamp(conditions.loss_percent, 0, 100);
    burst_end_ = loss == 100 ? 0 : static_cast<int>(kMillion / burst);
    burst_start_ = loss == 100 ? kMillion
                               : static_cast<int>(std::min<std::int64_t>(
                                     kMillion, (kMillion * loss + burst * (100 - loss) / 2) /
                                                   (burst * (100 - loss))));
}

Time Impairment::draw_stall_gap() {
    const std::int64_t every = conditions_.spike_every.count();
    return Time{every / 2 + stall_random_.below(static_cast<int>(every + 1))};
}

Time Impairment::stall_end(Time now) {
    if (!stalls()) {
        return now;
    }
    const Time length = conditions_.spike_length;
    while (stall_start_ + length <= now) {
        // Stalls never overlap.
        stall_start_ += std::max(draw_stall_gap(), length);
    }
    return now >= stall_start_ ? stall_start_ + length : now;
}

bool Impairment::next_in_burst() {
    const int draw = extra_random_.below(kMillion);
    in_burst_ = in_burst_ ? draw >= burst_end_ : draw < burst_start_;
    return in_burst_;
}

void Impairment::send(Time now, std::span<const std::uint8_t> bytes) {
    // Always five draws per packet, even when some are not used. The fate of
    // packet N then depends on the seed and N only: changing the latency, or
    // what happened to earlier packets, does not shift the luck of later ones.
    const bool independent_loss = happens(random_, conditions_.loss_percent);
    const bool is_duplicated = happens(random_, conditions_.duplicate_percent);
    const bool is_held_back = happens(random_, conditions_.reorder_percent);
    const Time jitter = draw_jitter(random_, conditions_.jitter);
    const Time copy_jitter = draw_jitter(random_, conditions_.jitter);
    // In bursts, the loss comes from the second generator instead.
    const bool is_lost = conditions_.burst_packets > 1 ? next_in_burst() : independent_loss;

    ++stats_.sent;
    if (is_lost) {
        ++stats_.lost;
        return;
    }

    const Time leaves = stall_end(now);
    const bool rerouted = conditions_.change_at > Time{0} && leaves >= conditions_.change_at;
    const Time latency = rerouted ? conditions_.changed_latency : conditions_.latency;
    const auto deliver_after = [&](Time delay) {
        in_flight_.emplace(leaves + std::max(delay, Time{0}), Packet(bytes.begin(), bytes.end()));
    };
    stats_.held_back += is_held_back ? 1 : 0;
    deliver_after(latency + jitter + (is_held_back ? kReorderDelay : Time{0}));
    if (is_duplicated) {
        ++stats_.duplicated;
        deliver_after(latency + copy_jitter);
    }
}

std::optional<Packet> Impairment::take_due(Time now) {
    const auto first = in_flight_.begin();
    if (first == in_flight_.end() || first->first > now) {
        return std::nullopt;
    }
    Packet packet = std::move(first->second);
    in_flight_.erase(first);
    return packet;
}

ImpairedTransport::ImpairedTransport(Transport& inner, const Conditions& conditions,
                                     std::uint64_t seed)
    : inner_(inner), impairment_(conditions, seed) {}

void ImpairedTransport::advance_to(Time now) {
    now_ = now;
    while (const auto packet = impairment_.take_due(now_)) {
        inner_.send(*packet);
    }
}

void ImpairedTransport::send(std::span<const std::uint8_t> bytes) {
    impairment_.send(now_, bytes);
    advance_to(now_);  // With no latency, the packet leaves at once.
}

}  // namespace net
