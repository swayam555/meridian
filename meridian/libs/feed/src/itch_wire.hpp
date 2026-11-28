// Private: the generic field writer / reader behind every encode and decode. Callers check lengths first.
#pragma once
#include <cstdint>
#include <cstring>

#include "meridian/core/bytes.hpp"
#include "meridian/feed/itch_codec.hpp"

namespace meridian::feed::detail {

struct Writer {
    std::byte* p;
    void operator()(char c) { *p++ = static_cast<std::byte>(c); }
    void operator()(std::uint32_t x) { core::store_be32(p, x), p += 4; }
    void operator()(std::uint64_t x) { core::store_be64(p, x), p += 8; }
    template <std::size_t N>
    void operator()(const char (&a)[N]) {
        std::memcpy(p, a, N), p += N;
    }
};

struct Reader {
    const std::byte* p;
    void operator()(char& c) { c = static_cast<char>(*p++); }
    void operator()(std::uint32_t& x) { x = core::load_be32(p), p += 4; }
    void operator()(std::uint64_t& x) { x = core::load_be64(p), p += 8; }
    template <std::size_t N>
    void operator()(char (&a)[N]) {
        std::memcpy(a, p, N), p += N;
    }
};

struct Sizer {
    std::size_t n = kHeaderBytes;
    template <class T>
    void operator()(const T&) {
        n += sizeof(T);
    }
};

template <class M>
std::size_t body_size() {
    M m;
    Sizer s;
    M::body(m, s);
    return s.n;
}

template <class M>
std::size_t encode_msg(const M& m, std::span<std::byte> out) {
    const std::size_t len = message_length(M::kType);
    if (out.size() < len) return 0;
    std::byte* p = out.data();
    p[0] = static_cast<std::byte>(M::kType);
    core::store_be16(p + 1, m.h.locate);
    core::store_be16(p + 3, m.h.tracking);
    core::store_be48(p + 5, m.h.ts_ns);
    Writer w{p + kHeaderBytes};
    M::body(m, w);
    return len;
}

}  // namespace meridian::feed::detail
