#include "net/simulated_network.hpp"

namespace net {

SimulatedNetwork::SimulatedNetwork(const Conditions& conditions, std::uint64_t seed)
    : SimulatedNetwork(conditions, conditions, util::Random(seed)) {}

SimulatedNetwork::SimulatedNetwork(const Conditions& from_0, const Conditions& from_1,
                                   std::uint64_t seed)
    : SimulatedNetwork(from_0, from_1, util::Random(seed)) {}

// Each direction has its own generator, so that traffic one way never changes
// what is lost the other way.
SimulatedNetwork::SimulatedNetwork(const Conditions& from_0, const Conditions& from_1,
                                   util::Random seeds)
    : directions_{Impairment(from_0, seeds.next()), Impairment(from_1, seeds.next())},
      endpoints_{Endpoint(*this, 0), Endpoint(*this, 1)} {}

void SimulatedNetwork::Endpoint::send(std::span<const std::uint8_t> bytes) {
    network_.directions_[machine_].send(network_.now_, bytes);
}

std::optional<Packet> SimulatedNetwork::Endpoint::receive() {
    return network_.directions_[1 - machine_].take_due(network_.now_);
}

}  // namespace net
