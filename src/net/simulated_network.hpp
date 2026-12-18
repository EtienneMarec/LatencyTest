#pragma once

#include <array>
#include <cstdint>

#include "net/impairment.hpp"
#include "net/transport.hpp"
#include "util/random.hpp"

namespace net {

// Two machines, 0 and 1, joined by an unreliable connection. It has no clock:
// the caller moves time forward, so a run can be repeated exactly.
class SimulatedNetwork {
public:
    SimulatedNetwork(const Conditions& conditions, std::uint64_t seed);
    // Each direction with its own conditions: those of the packets machine 0
    // sends, and those of the packets machine 1 sends.
    SimulatedNetwork(const Conditions& from_0, const Conditions& from_1, std::uint64_t seed);

    // Endpoints point back into the network, so it must stay where it is.
    SimulatedNetwork(const SimulatedNetwork&) = delete;
    SimulatedNetwork& operator=(const SimulatedNetwork&) = delete;

    void advance_to(Time now) { now_ = now; }

    [[nodiscard]] Transport& endpoint(int machine) { return endpoints_[machine]; }

    // What happened to the packets sent by this machine.
    [[nodiscard]] const Stats& stats(int sender) const { return directions_[sender].stats(); }

private:
    SimulatedNetwork(const Conditions& from_0, const Conditions& from_1, util::Random seeds);

    class Endpoint final : public Transport {
    public:
        Endpoint(SimulatedNetwork& network, int machine) : network_(network), machine_(machine) {}
        void send(std::span<const std::uint8_t> bytes) override;
        std::optional<Packet> receive() override;

    private:
        SimulatedNetwork& network_;
        int machine_;
    };

    Time now_{0};
    std::array<Impairment, 2> directions_;  // Indexed by sender.
    std::array<Endpoint, 2> endpoints_;
};

}  // namespace net
