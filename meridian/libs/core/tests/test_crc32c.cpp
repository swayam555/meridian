#include <qc/test.hpp>

#include <cstdint>
#include <cstring>
#include <vector>

#include "meridian/core/crc32c.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian::core;

namespace {
std::span<const std::byte> sp(const std::vector<std::byte>& v) { return {v.data(), v.size()}; }
std::vector<std::byte> bytes_of(const char* s) {
    std::vector<std::byte> v(std::strlen(s));
    std::memcpy(v.data(), s, v.size());
    return v;
}

// Independent bitwise reference, written from the definition (reflected poly 0x82F63B78, init/xorout 0xFFFFFFFF).
std::uint32_t crc_ref(const std::vector<std::byte>& d, std::uint32_t crc = 0) {
    std::uint32_t c = ~crc;
    for (const std::byte b : d) {
        c ^= static_cast<std::uint32_t>(b);
        for (int i = 0; i < 8; ++i) c = (c & 1u) ? (c >> 1) ^ 0x82F63B78u : (c >> 1);
    }
    return ~c;
}
}  // namespace

TEST_CASE("crc32c check value") {
    const auto v = bytes_of("123456789");
    CHECK(crc32c(sp(v)) == 0xE3069283u);  // exact: the standard CRC-32C check value
    CHECK(crc_ref(v) == 0xE3069283u);
    CHECK(crc32c_bytewise(sp(v)) == 0xE3069283u);
    CHECK(crc32c({}) == 0u);  // empty input, crc 0 in: unchanged
}

TEST_CASE("crc32c RFC 3720 B.4 vectors, verified against the bitwise reference") {
    std::vector<std::byte> zeros(32, std::byte{0}), ones(32, std::byte{0xFF}), inc(32), dec(32);
    for (int i = 0; i < 32; ++i) {
        inc[static_cast<std::size_t>(i)] = static_cast<std::byte>(i);
        dec[static_cast<std::size_t>(i)] = static_cast<std::byte>(31 - i);
    }
    // Step 1: the recalled constants must equal the bitwise reference (the reference wins if they disagree).
    CHECK(crc_ref(zeros) == 0x8A9136AAu);
    CHECK(crc_ref(ones) == 0x62A8AB43u);
    CHECK(crc_ref(inc) == 0x46DD794Eu);
    CHECK(crc_ref(dec) == 0x113FDB5Cu);
    // Step 2: slicing-by-8 agrees.
    CHECK(crc32c(sp(zeros)) == 0x8A9136AAu);
    CHECK(crc32c(sp(ones)) == 0x62A8AB43u);
    CHECK(crc32c(sp(inc)) == 0x46DD794Eu);
    CHECK(crc32c(sp(dec)) == 0x113FDB5Cu);
}

TEST_CASE("crc32c slicing-by-8 equals bitwise for 10000 random lengths 0-4096") {
    auto rng = make_stream(11, 0, RngPurpose::TestData);
    std::vector<std::byte> buf(4096 + 16);
    for (auto& b : buf) b = static_cast<std::byte>(rng.next_u32() & 0xFFu);
    for (int t = 0; t < 10000; ++t) {
        const auto len = static_cast<std::size_t>(rng.uniform_int(0, 4096));
        const auto off = static_cast<std::size_t>(rng.uniform_int(0, 15));  // unaligned starts
        const std::vector<std::byte> d(buf.begin() + static_cast<std::ptrdiff_t>(off),
                                       buf.begin() + static_cast<std::ptrdiff_t>(off + len));
        const std::uint32_t want = crc_ref(d);
        REQUIRE(crc32c(sp(d)) == want);  // exact
        REQUIRE(crc32c_bytewise(sp(d)) == want);
    }
}

TEST_CASE("crc32c incremental: crc(b, crc(a)) == crc(a||b) for random splits") {
    auto rng = make_stream(12, 0, RngPurpose::TestData);
    for (int t = 0; t < 2000; ++t) {
        const auto len = static_cast<std::size_t>(rng.uniform_int(0, 512));
        std::vector<std::byte> d(len);
        for (auto& b : d) b = static_cast<std::byte>(rng.next_u32() & 0xFFu);
        const auto cut = static_cast<std::size_t>(rng.uniform_int(0, static_cast<std::int64_t>(len)));
        const std::uint32_t part = crc32c(std::span<const std::byte>(d.data(), cut));
        const std::uint32_t full = crc32c(std::span<const std::byte>(d.data() + cut, len - cut), part);
        REQUIRE(full == crc32c(sp(d)));  // exact
    }
}
