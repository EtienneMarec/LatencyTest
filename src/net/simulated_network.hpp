#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <map>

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

// Two machines, 0 and 1, joined by an unreliable connection. It has no clock:
// the caller moves time forward, so a run can be repeated exactly.
class SimulatedNetwork {
public:
    SimulatedNetwork(const Conditions& conditions, std::uint64_t seed);

    // Endpoints point back into the network, so it must stay where it is.
    SimulatedNetwork(const SimulatedNetwork&) = delete;
    SimulatedNetwork& operator=(const SimulatedNetwork&) = delete;

    void advance_to(Time now) { now_ = now; }

    [[nodiscard]] Transport& endpoint(int machine) { return endpoints_[machine]; }

    // What happened to the packets sent by this machine.
    [[nodiscard]] const Stats& stats(int sender) const { return directions_[sender].stats; }

private:
    struct Direction {
        util::Random random;
        Stats stats;
        // By arrival time; packets arriving together keep their sending order.
        std::multimap<Time, Packet> in_flight;
    };

    SimulatedNetwork(const Conditions& conditions, util::Random seeds);

    class Endpoint final : public Transport {
    public:
        Endpoint(SimulatedNetwork& network, int machine) : network_(network), machine_(machine) {}
        void send(std::span<const std::uint8_t> bytes) override;
        std::optional<Packet> receive() override;

    private:
        SimulatedNetwork& network_;
        int machine_;
    };

    Conditions conditions_;
    Time now_{0};
    std::array<Direction, 2> directions_;  // Indexed by sender.
    std::array<Endpoint, 2> endpoints_;
};

}  // namespace net
