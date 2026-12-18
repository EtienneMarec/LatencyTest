#include "net/simulated_network.hpp"

namespace net {

SimulatedNetwork::SimulatedNetwork(const Conditions& conditions, std::uint64_t seed)
    : SimulatedNetwork(conditions, util::Random(seed)) {}

// Each direction has its own generator, so that traffic one way never changes
// what is lost the other way.
SimulatedNetwork::SimulatedNetwork(const Conditions& conditions, util::Random seeds)
    : directions_{Impairment(conditions, seeds.next()), Impairment(conditions, seeds.next())},
      endpoints_{Endpoint(*this, 0), Endpoint(*this, 1)} {}

void SimulatedNetwork::Endpoint::send(std::span<const std::uint8_t> bytes) {
    network_.directions_[machine_].send(network_.now_, bytes);
}

std::optional<Packet> SimulatedNetwork::Endpoint::receive() {
    return network_.directions_[1 - machine_].take_due(network_.now_);
}

}  // namespace net
