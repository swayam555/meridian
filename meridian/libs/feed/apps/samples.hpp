// Seeded random messages of any ITCH type (arbitrary field bytes, valid buy/sell indicators). Shared by the codec
// tests, the fuzz seed corpus and the bench.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/feed/itch_codec.hpp"

namespace meridian::feed::samples {

struct Filler {
    qc::RngStream& r;
    std::uint64_t bits(std::int64_t hi) { return static_cast<std::uint64_t>(r.uniform_int(0, hi)); }
    std::uint64_t u64() { return (bits(0xFFFFFFFFLL) << 32) | bits(0xFFFFFFFFLL); }
    void operator()(char& c) { c = static_cast<char>(bits(255)); }
    void operator()(std::uint32_t& x) { x = static_cast<std::uint32_t>(bits(0xFFFFFFFFLL)); }
    void operator()(std::uint64_t& x) { x = u64(); }
    template <std::size_t N>
    void operator()(char (&a)[N]) {
        for (char& c : a) (*this)(c);
    }
};

template <class M>
M random_message(qc::RngStream& r) {
    M m;
    Filler f{r};
    m.h.locate = static_cast<std::uint16_t>(f.bits(0xFFFF));
    m.h.tracking = static_cast<std::uint16_t>(f.bits(0xFFFF));
    m.h.ts_ns = f.u64() & 0xFFFFFFFFFFFFULL;
    M::body(m, f);
    if constexpr (requires { m.side; }) m.side = f.bits(1) ? 'S' : 'B';
    return m;
}

template <class M>
std::vector<std::byte> encoded(const M& m) {
    std::array<std::byte, kMaxMessageBytes> buf{};
    const std::size_t n = encode(m, buf);
    return {buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n)};
}

// One encoded message per type, in MERIDIAN_ITCH_MESSAGES order.
inline std::vector<std::vector<std::byte>> one_of_each(std::uint64_t seed) {
    qc::RngStream r(seed, 0, 10);
    std::vector<std::vector<std::byte>> out;
#define MERIDIAN_X(Name, Type, Method) out.push_back(encoded(random_message<Name>(r)));
    MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
    return out;
}

}  // namespace meridian::feed::samples
