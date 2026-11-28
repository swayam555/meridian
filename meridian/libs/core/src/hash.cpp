#include "meridian/core/hash.hpp"

namespace meridian::core {

std::uint64_t fnv1a64(std::span<const std::byte> data, std::uint64_t h) noexcept {
    for (const std::byte b : data) {
        h ^= static_cast<std::uint64_t>(b);
        h *= kFnvPrime;
    }
    return h;
}

void StateHasher::str(std::string_view s) noexcept {
    for (const char c : s) {
        h_ ^= static_cast<std::uint8_t>(c);
        h_ *= kFnvPrime;
    }
}

}  // namespace meridian::core
