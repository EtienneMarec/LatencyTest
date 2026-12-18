#include "net/impairment.hpp"

#include <algorithm>

namespace net {

namespace {

bool happens(util::Random& random, int percent) {
    return random.below(100) < percent;
}

// Uniform between -jitter and +jitter.
Time draw_jitter(util::Random& random, Time jitter) {
    return Time{random.below(static_cast<int>(2 * jitter.count() + 1))} - jitter;
}

}  // namespace

Impairment::Impairment(const Conditions& conditions, std::uint64_t seed)
    : conditions_(conditions), random_(seed) {}

void Impairment::send(Time now, std::span<const std::uint8_t> bytes) {
    // Always five draws per packet, even when some are not used. The fate of
    // packet N then depends on the seed and N only: changing the latency, or
    // what happened to earlier packets, does not shift the luck of later ones.
    const bool is_lost = happens(random_, conditions_.loss_percent);
    const bool is_duplicated = happens(random_, conditions_.duplicate_percent);
    const bool is_held_back = happens(random_, conditions_.reorder_percent);
    const Time jitter = draw_jitter(random_, conditions_.jitter);
    const Time copy_jitter = draw_jitter(random_, conditions_.jitter);

    ++stats_.sent;
    if (is_lost) {
        ++stats_.lost;
        return;
    }

    const auto deliver_after = [&](Time delay) {
        in_flight_.emplace(now + std::max(delay, Time{0}), Packet(bytes.begin(), bytes.end()));
    };
    stats_.held_back += is_held_back ? 1 : 0;
    deliver_after(conditions_.latency + jitter + (is_held_back ? kReorderDelay : Time{0}));
    if (is_duplicated) {
        ++stats_.duplicated;
        deliver_after(conditions_.latency + copy_jitter);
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
