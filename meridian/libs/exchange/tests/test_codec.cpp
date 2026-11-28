// Codec: decode(encode(x)) == x, canonical bytes, truncation and out-of-range enums rejected (property P-8).
#include <qc/test.hpp>

#include <algorithm>
#include <array>
#include <vector>

#include "codec_gen.hpp"
#include "meridian/core/bytes.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/codec.hpp"

using namespace meridian;
using namespace meridian::exchange;

namespace {
using CmdBuf = std::array<std::byte, kCommandBytes>;
using EvBuf = std::array<std::byte, kEventBytes>;
}  // namespace

TEST_CASE("round trip: 1e5 random commands and events are the identity, bytes are canonical") {
    auto rng = core::make_stream(11, 0, core::RngPurpose::TestData);
    cgen::Gen g{rng};
    for (int i = 0; i < 100000; ++i) {
        const Command c = g.command();
        CmdBuf a{}, a2{};
        REQUIRE(encode_command(c, a) == kCommandBytes);
        const auto d = decode_command(a);
        REQUIRE(d.has_value());
        REQUIRE(*d == c);
        encode_command(*d, a2);
        REQUIRE(a == a2);

        const Event e = g.event();
        EvBuf b{}, b2{};
        REQUIRE(encode_event(e, b) == kEventBytes);
        const auto f = decode_event(b);
        REQUIRE(f.has_value());
        REQUIRE(*f == e);
        encode_event(*f, b2);
        REQUIRE(b == b2);
    }
}

TEST_CASE("layout is little-endian and fixed") {
    Command c;
    c.kind = Command::Kind::Cancel;
    c.ts = 0x0102030405060708;
    CmdBuf a{};
    encode_command(c, a);
    CHECK(a[0] == std::byte{1});
    CHECK(a[1] == std::byte{8});
    CHECK(a[8] == std::byte{1});
    Event e;
    e.seq = 0x1122;
    EvBuf b{};
    encode_event(e, b);
    CHECK(b[1] == std::byte{0x22});
    CHECK(b[2] == std::byte{0x11});
}

TEST_CASE("truncated input decodes to nullopt at every length; trailing bytes are ignored") {
    auto rng = core::make_stream(12, 0, core::RngPurpose::TestData);
    cgen::Gen g{rng};
    for (int i = 0; i < 50; ++i) {
        const Command c = g.command();
        const Event e = g.event();
        std::vector<std::byte> a(kCommandBytes + 3), b(kEventBytes + 3);
        encode_command(c, a);
        encode_event(e, b);
        for (std::size_t n = 0; n < kCommandBytes; ++n) REQUIRE(!decode_command(std::span(a).first(n)).has_value());
        for (std::size_t n = 0; n < kEventBytes; ++n) REQUIRE(!decode_event(std::span(b).first(n)).has_value());
        CHECK(*decode_command(a) == c);
        CHECK(*decode_event(b) == e);
    }
}

TEST_CASE("encode into a too-small buffer writes nothing and returns 0") {
    std::vector<std::byte> small(kCommandBytes - 1, std::byte{0xAB});
    CHECK(encode_command(Command{}, small) == 0);
    CHECK(std::all_of(small.begin(), small.end(), [](std::byte x) { return x == std::byte{0xAB}; }));
    std::vector<std::byte> small2(kEventBytes - 1);
    CHECK(encode_event(Event{}, small2) == 0);
}

TEST_CASE("every byte value of every position either decodes canonically or is rejected") {
    // Exhaustive over single-byte substitutions of one valid encoding: no value may decode lossily.
    CmdBuf a{};
    encode_command(Command{}, a);
    int rejected = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        for (int v = 0; v < 256; ++v) {
            CmdBuf m = a;
            m[i] = static_cast<std::byte>(v);
            const auto d = decode_command(m);
            if (!d) {
                ++rejected;
                continue;
            }
            CmdBuf back{};
            encode_command(*d, back);
            REQUIRE(back == m);
        }
    CHECK(rejected > 0);
    EvBuf b{};
    encode_event(Event{}, b);
    for (std::size_t i = 0; i < b.size(); ++i)
        for (int v = 0; v < 256; ++v) {
            EvBuf m = b;
            m[i] = static_cast<std::byte>(v);
            const auto d = decode_event(m);
            if (!d) continue;
            EvBuf back{};
            encode_event(*d, back);
            REQUIRE(back == m);
        }
}
