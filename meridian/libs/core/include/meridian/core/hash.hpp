// FNV-1a 64 state fingerprint. Not a cryptographic hash.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace meridian::core {

inline constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

// Plain FNV-1a 64 over raw bytes (the reference function).
[[nodiscard]] std::uint64_t fnv1a64(std::span<const std::byte> data, std::uint64_t h = kFnvOffset) noexcept;

// Field-wise hasher: integers enter as little-endian bytes of their stated width, doubles by bit pattern (so +0.0
// and -0.0 differ and NaN payloads count). bytes()/str() hash the raw bytes with NO length prefix, so str("a")
// digests to the FNV reference value; callers that need framing hash a length with u64() first.
class StateHasher {
  public:
    void u64(std::uint64_t v) noexcept { mix(v, 8); }
    void i64(std::int64_t v) noexcept { mix(static_cast<std::uint64_t>(v), 8); }
    void u32(std::uint32_t v) noexcept { mix(v, 4); }
    void f64(double v) noexcept { mix(std::bit_cast<std::uint64_t>(v), 8); }
    void bytes(std::span<const std::byte> b) noexcept { h_ = fnv1a64(b, h_); }
    void str(std::string_view s) noexcept;
    [[nodiscard]] std::uint64_t digest() const noexcept { return h_; }

  private:
    void mix(std::uint64_t v, int n) noexcept {
        for (int i = 0; i < n; ++i) {
            h_ ^= (v >> (8 * i)) & 0xFFu;
            h_ *= kFnvPrime;
        }
    }
    std::uint64_t h_ = kFnvOffset;
};

}  // namespace meridian::core
