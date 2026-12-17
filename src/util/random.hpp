#pragma once

#include <cstdint>

namespace util {

// SplitMix64: tiny, and identical on every platform. The standard library's
// distributions are not: each compiler is free to implement them its own way.
class Random {
public:
    explicit constexpr Random(std::uint64_t seed) : state_(seed) {}

    constexpr std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15U;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9U;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBU;
        return z ^ (z >> 31U);
    }

    // Uniform in [0, bound), up to a bias far too small to matter here.
    constexpr int below(int bound) {
        return static_cast<int>(next() % static_cast<std::uint64_t>(bound));
    }

private:
    std::uint64_t state_;
};

}  // namespace util
