// CRC-32C (Castagnoli, reflected polynomial 0x82F63B78), software slicing-by-8.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace meridian::core {
// Incremental: crc32c(b, crc32c(a)) == crc32c(a || b). Start with crc = 0. Check value: crc32c("123456789") == 0xE3069283.
[[nodiscard]] std::uint32_t crc32c(std::span<const std::byte> data, std::uint32_t crc = 0) noexcept;
// Byte-at-a-time reference (used by tests and to document the algorithm).
[[nodiscard]] std::uint32_t crc32c_bytewise(std::span<const std::byte> data, std::uint32_t crc = 0) noexcept;
}  // namespace meridian::core
