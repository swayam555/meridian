// Portable big/little-endian field loads and stores (memcpy based: safe at any alignment, ubsan clean).
#pragma once
#include <cstddef>
#include <cstdint>

namespace meridian::core {

namespace detail {
inline std::uint64_t load_be(const std::byte* p, int n) noexcept {
    std::uint64_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 8) | static_cast<std::uint64_t>(p[i]);
    return v;
}
inline std::uint64_t load_le(const std::byte* p, int n) noexcept {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | static_cast<std::uint64_t>(p[i]);
    return v;
}
inline void store_be(std::byte* p, std::uint64_t v, int n) noexcept {
    for (int i = n - 1; i >= 0; --i, v >>= 8) p[i] = static_cast<std::byte>(v & 0xFFu);
}
inline void store_le(std::byte* p, std::uint64_t v, int n) noexcept {
    for (int i = 0; i < n; ++i, v >>= 8) p[i] = static_cast<std::byte>(v & 0xFFu);
}
}  // namespace detail

inline std::uint16_t load_be16(const std::byte* p) noexcept { return static_cast<std::uint16_t>(detail::load_be(p, 2)); }
inline std::uint32_t load_be32(const std::byte* p) noexcept { return static_cast<std::uint32_t>(detail::load_be(p, 4)); }
inline std::uint64_t load_be48(const std::byte* p) noexcept { return detail::load_be(p, 6); }
inline std::uint64_t load_be64(const std::byte* p) noexcept { return detail::load_be(p, 8); }
inline std::uint16_t load_le16(const std::byte* p) noexcept { return static_cast<std::uint16_t>(detail::load_le(p, 2)); }
inline std::uint32_t load_le32(const std::byte* p) noexcept { return static_cast<std::uint32_t>(detail::load_le(p, 4)); }
inline std::uint64_t load_le48(const std::byte* p) noexcept { return detail::load_le(p, 6); }
inline std::uint64_t load_le64(const std::byte* p) noexcept { return detail::load_le(p, 8); }

inline void store_be16(std::byte* p, std::uint16_t v) noexcept { detail::store_be(p, v, 2); }
inline void store_be32(std::byte* p, std::uint32_t v) noexcept { detail::store_be(p, v, 4); }
inline void store_be48(std::byte* p, std::uint64_t v) noexcept { detail::store_be(p, v, 6); }  // low 48 bits
inline void store_be64(std::byte* p, std::uint64_t v) noexcept { detail::store_be(p, v, 8); }
inline void store_le16(std::byte* p, std::uint16_t v) noexcept { detail::store_le(p, v, 2); }
inline void store_le32(std::byte* p, std::uint32_t v) noexcept { detail::store_le(p, v, 4); }
inline void store_le48(std::byte* p, std::uint64_t v) noexcept { detail::store_le(p, v, 6); }  // low 48 bits
inline void store_le64(std::byte* p, std::uint64_t v) noexcept { detail::store_le(p, v, 8); }

}  // namespace meridian::core
