#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <span>

#include "net/transport.hpp"
#include "util/random.hpp"

namespace net {

using Time = std::chrono::microseconds;

// What happens to packets in one direction. Two directions make a round trip,
// so a 150 ms round trip is a latency of 75 ms.
struct Conditions {
    Time latency{0};
    Time jitter{0};  // Each packet takes latency +/- jitter, uniformly.
    int loss_percent = 0;
    int duplicate_percent = 0;
    int reorder_percent = 0;  // Packets held back long enough to be overtaken.
};

// What this project aims for: 150 ms round trip and 5% loss. The other three are
// a choice, to exercise every defect at once.
inline constexpr Conditions kTargetConditions{.latency = Time{75'000},
                                              .jitter = Time{10'000},
                                              .loss_percent = 5,
                                              .duplicate_percent = 1,
                                              .reorder_percent = 1};

// Extra delay of a held back packet: three ticks, so later ones overtake it.
inline constexpr Time kReorderDelay{50'000};

struct Stats {
    int sent = 0;
    int lost = 0;
    int duplicated = 0;
    int held_back = 0;

    bool operator==(const Stats&) const = default;
};

// The bad luck of one direction: decides the fate of each packet sent, and
// holds it until it is due. It has no clock: the caller gives the time.
class Impairment {
public:
    Impairment(const Conditions& conditions, std::uint64_t seed);

    void send(Time now, std::span<const std::uint8_t> bytes);
    // The next packet due at `now` or before, in arrival order; packets due
    // at the same time keep their sending order.
    [[nodiscard]] std::optional<Packet> take_due(Time now);

    [[nodiscard]] const Stats& stats() const { return stats_; }

private:
    Conditions conditions_;
    util::Random random_;
    Stats stats_;
    std::multimap<Time, Packet> in_flight_;  // By arrival time.
};

// The same bad luck in front of another transport, such as a real UDP socket
// on a network too good to show anything: packets sent are held, lost or
// copied, then passed on when due. Received packets go straight through.
class ImpairedTransport final : public Transport {
public:
    // Keeps a reference to `inner`, which must outlive it.
    ImpairedTransport(Transport& inner, const Conditions& conditions, std::uint64_t seed);

    // Moves time forward and passes on the packets due. Call it often: a
    // packet leaves no earlier than the first call after it is due.
    void advance_to(Time now);

    void send(std::span<const std::uint8_t> bytes) override;
    [[nodiscard]] std::optional<Packet> receive() override { return inner_.receive(); }

    [[nodiscard]] const Stats& stats() const { return impairment_.stats(); }

private:
    Transport& inner_;
    Impairment impairment_;
    Time now_{0};
};

}  // namespace net
