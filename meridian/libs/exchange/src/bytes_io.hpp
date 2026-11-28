// Private: tiny little-endian byte writer / bounds-checked reader shared by the codec and save/load.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace meridian::exchange::detail {

class ByteWriter {
  public:
    explicit ByteWriter(std::vector<std::byte>& v) : v_(v) {}
    void u8(std::uint64_t x) { v_.push_back(static_cast<std::byte>(x & 0xFF)); }
    void le(std::uint64_t x, int n) {
        for (int i = 0; i < n; ++i) v_.push_back(static_cast<std::byte>((x >> (8 * i)) & 0xFF));
    }
    void u16(std::uint64_t x) { le(x, 2); }
    void u32(std::uint64_t x) { le(x, 4); }
    void u64(std::uint64_t x) { le(x, 8); }
    void i32(std::int32_t x) { le(static_cast<std::uint32_t>(x), 4); }
    void i64(std::int64_t x) { le(static_cast<std::uint64_t>(x), 8); }

  private:
    std::vector<std::byte>& v_;
};

class ByteReader {
  public:
    explicit ByteReader(std::span<const std::byte> s) : s_(s) {}
    bool ok() const { return ok_; }
    std::size_t pos() const { return pos_; }
    std::size_t remaining() const { return s_.size() - pos_; }
    std::uint64_t le(int n) {
        if (!ok_ || remaining() < static_cast<std::size_t>(n)) {
            ok_ = false;
            return 0;
        }
        std::uint64_t x = 0;
        for (int i = 0; i < n; ++i) x |= static_cast<std::uint64_t>(s_[pos_ + static_cast<std::size_t>(i)]) << (8 * i);
        pos_ += static_cast<std::size_t>(n);
        return x;
    }
    std::uint8_t u8() { return static_cast<std::uint8_t>(le(1)); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(le(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(le(4)); }
    std::uint64_t u64() { return le(8); }
    std::int32_t i32() { return static_cast<std::int32_t>(le(4)); }
    std::int64_t i64() { return static_cast<std::int64_t>(le(8)); }
    // Enum / bool bytes: fail the reader when out of range.
    std::uint8_t bounded(std::uint8_t max_inclusive) {
        const std::uint8_t v = u8();
        if (v > max_inclusive) ok_ = false;
        return ok_ ? v : 0;
    }

  private:
    std::span<const std::byte> s_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

}  // namespace meridian::exchange::detail
