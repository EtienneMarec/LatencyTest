#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace net {

using Packet = std::vector<std::uint8_t>;

// One end of a connection between two machines, with UDP's promises: a packet
// arrives whole or not at all, possibly twice, possibly out of order.
class Transport {
public:
    virtual ~Transport() = default;

    virtual void send(std::span<const std::uint8_t> bytes) = 0;

    // Returns one packet that has already arrived, or nothing. Never waits.
    [[nodiscard]] virtual std::optional<Packet> receive() = 0;
};

}  // namespace net
