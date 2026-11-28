#include "price_ladder.hpp"

namespace meridian::exchange::detail {

Bitmap::Bitmap(std::uint64_t nbits) : nbits_(nbits) {
    std::uint64_t n = nbits;
    do {
        n = (n + 63) / 64;
        lv_.emplace_back(n, 0ULL);
    } while (n > 1);
}

std::int64_t Bitmap::next_ge(std::uint64_t i) const noexcept {
    std::size_t l = 0;
    std::uint64_t idx = i;
    for (;;) {
        if (l >= lv_.size()) return -1;
        const std::uint64_t w = idx >> 6;
        if (w >= lv_[l].size()) return -1;
        const std::uint64_t m = lv_[l][w] & (~0ULL << (idx & 63));
        if (m != 0) {
            idx = (w << 6) | static_cast<std::uint64_t>(std::countr_zero(m));
            while (l > 0) {
                --l;
                idx = (idx << 6) | static_cast<std::uint64_t>(std::countr_zero(lv_[l][idx]));
            }
            return static_cast<std::int64_t>(idx);
        }
        idx = w + 1;  // at the next level the bit index is the word index below
        ++l;
    }
}

std::int64_t Bitmap::prev_le(std::uint64_t i) const noexcept {
    std::size_t l = 0;
    std::uint64_t idx = i;
    for (;;) {
        const std::uint64_t w = idx >> 6;
        const std::uint64_t m = lv_[l][w] & (~0ULL >> (63 - (idx & 63)));
        if (m != 0) {
            idx = (w << 6) | static_cast<std::uint64_t>(63 - std::countl_zero(m));
            while (l > 0) {
                --l;
                idx = (idx << 6) | static_cast<std::uint64_t>(63 - std::countl_zero(lv_[l][idx]));
            }
            return static_cast<std::int64_t>(idx);
        }
        if (w == 0 || l + 1 >= lv_.size()) return -1;
        idx = w - 1;
        ++l;
    }
}

std::uint64_t Bitmap::count_bits() const noexcept {
    std::uint64_t c = 0;
    for (const std::uint64_t w : lv_[0]) c += static_cast<std::uint64_t>(std::popcount(w));
    return c;
}

}  // namespace meridian::exchange::detail
