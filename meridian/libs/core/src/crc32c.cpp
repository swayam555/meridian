#include "meridian/core/crc32c.hpp"

#include <array>

#include "meridian/core/bytes.hpp"

namespace meridian::core {
namespace {

constexpr std::uint32_t kPoly = 0x82F63B78u;  // reflected Castagnoli polynomial

using Tables = std::array<std::array<std::uint32_t, 256>, 8>;

// T[0] is the classic byte table; T[k][i] is the CRC of byte i followed by k zero bytes.
constexpr Tables make_tables() {
    Tables t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int b = 0; b < 8; ++b) c = (c & 1u) ? (c >> 1) ^ kPoly : (c >> 1);
        t[0][i] = c;
    }
    for (std::uint32_t i = 0; i < 256; ++i)
        for (std::size_t k = 1; k < 8; ++k) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 0xFFu];
    return t;
}
constexpr Tables kT = make_tables();

}  // namespace

std::uint32_t crc32c_bytewise(std::span<const std::byte> data, std::uint32_t crc) noexcept {
    std::uint32_t c = ~crc;
    for (const std::byte b : data) c = (c >> 8) ^ kT[0][(c ^ static_cast<std::uint32_t>(b)) & 0xFFu];
    return ~c;
}

std::uint32_t crc32c(std::span<const std::byte> data, std::uint32_t crc) noexcept {
    std::uint32_t c = ~crc;
    const std::byte* p = data.data();
    std::size_t n = data.size();
    while (n >= 8) {
        const std::uint32_t lo = load_le32(p) ^ c;
        const std::uint32_t hi = load_le32(p + 4);
        c = kT[7][lo & 0xFFu] ^ kT[6][(lo >> 8) & 0xFFu] ^ kT[5][(lo >> 16) & 0xFFu] ^ kT[4][lo >> 24] ^
            kT[3][hi & 0xFFu] ^ kT[2][(hi >> 8) & 0xFFu] ^ kT[1][(hi >> 16) & 0xFFu] ^ kT[0][hi >> 24];
        p += 8;
        n -= 8;
    }
    while (n-- > 0) c = (c >> 8) ^ kT[0][(c ^ static_cast<std::uint32_t>(*p++)) & 0xFFu];
    return ~c;
}

}  // namespace meridian::core
