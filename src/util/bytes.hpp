#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace util {

// Writes integers as little-endian bytes, the same on every machine.
class ByteWriter {
public:
    void u8(std::uint8_t value) { put(value, 1); }
    void u16(std::uint16_t value) { put(value, 2); }
    void u32(std::uint32_t value) { put(value, 4); }
    void u64(std::uint64_t value) { put(value, 8); }
    void i32(std::int32_t value) { u32(static_cast<std::uint32_t>(value)); }

    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    void put(std::uint64_t value, int size) {
        for (int i = 0; i < size; ++i) {
            bytes_.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFU));
        }
    }

    std::vector<std::uint8_t> bytes_;
};

// Reads them back. Data from a file or a network can be cut short: past the
// end, every read gives 0 and complete() turns false for good.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::uint8_t u8() { return static_cast<std::uint8_t>(get(1)); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(get(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(get(4)); }
    std::uint64_t u64() { return get(8); }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }

    // True when every read succeeded and nothing is left over.
    [[nodiscard]] bool complete() const { return !overrun_ && bytes_.empty(); }
    [[nodiscard]] std::size_t remaining() const { return bytes_.size(); }

private:
    std::uint64_t get(std::size_t size) {
        if (overrun_ || bytes_.size() < size) {
            overrun_ = true;
            return 0;
        }
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < size; ++i) {
            value |= std::uint64_t{bytes_[i]} << (8 * i);
        }
        bytes_ = bytes_.subspan(size);
        return value;
    }

    std::span<const std::uint8_t> bytes_;
    bool overrun_ = false;
};

}  // namespace util
