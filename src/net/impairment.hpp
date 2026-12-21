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
    // The mean length of a run of lost packets. 1: each packet is lost on its
    // own. Above 1: the network is either good (nothing lost) or bad
    // (everything lost), and switches so that the share lost is still
    // loss_percent and a bad stretch lasts this many packets on average.
    int burst_packets = 1;
    // Stalls: the link stops for spike_length, about every spike_every (from
    // one stall's start to the next, uniformly between half and one and a
    // half times). A packet sent during a stall leaves at its end, then takes
    // its usual latency. Off while either is 0.
    Time spike_every{0};
    Time spike_length{0};
    // A change of route: a packet that leaves at change_at or later takes
    // changed_latency instead of latency. Packets on their way keep their
    // arrival time, so when the latency drops, later packets overtake them.
    // Draws nothing. Off while change_at is 0.
    Time change_at{0};
    Time changed_latency{0};

    bool operator==(const Conditions&) const = default;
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

    // When a packet sent at `now` leaves: the end of the stall `now` falls
    // in, or `now`. The stalls depend on the seed only, not on the packets.
    // Times asked must not go back.
    [[nodiscard]] Time stall_end(Time now);

private:
    // Whether the next packet is lost, when losses come in bursts.
    bool next_in_burst();
    [[nodiscard]] bool stalls() const {
        return conditions_.spike_every > Time{0} && conditions_.spike_length > Time{0};
    }
    // From one stall's start to the next.
    Time draw_stall_gap();

    Conditions conditions_;
    util::Random random_;
    // Draws for features that today's settings leave off, so that turning
    // one on leaves the five draws of every packet where they were.
    util::Random extra_random_;
    // Chances, in millionths, to start a burst at a packet and to end one.
    int burst_start_ = 0;
    int burst_end_ = 0;
    bool in_burst_ = false;
    // Its own generator, so that stalls fall at the same times whatever
    // packets are sent, and whatever the burst state drew.
    util::Random stall_random_;
    Time stall_start_{0};  // Of the current or next stall.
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
