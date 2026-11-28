// Frame round trips and every parser error class from hand-made bytes, with the state afterwards.
#include <qc/test.hpp>

#include <algorithm>

#include "gw_gen.hpp"
#include "meridian/core/bytes.hpp"
#include "meridian/core/crc32c.hpp"

using namespace gwtest;

namespace {
struct Parsed {
    ParseError err;
    FrameHeader h;
    Bytes payload;
};
Parsed next(FrameParser& p) {
    Parsed r;
    std::span<const std::byte> pl;
    r.err = p.next(r.h, pl);
    r.payload.assign(pl.begin(), pl.end());
    return r;
}
void recrc(Bytes& f) { core::store_le32(f.data() + f.size() - 4, core::crc32c({f.data() + 4, f.size() - 8})); }
}  // namespace

TEST_CASE("every message type round trips through a frame") {
    Seq seq = 1;
    for (const MsgType t : kAllTypes) {
        const Bytes pl = sample_payload(t);
        const Bytes f = frame(t, seq, pl);
        CHECK(f.size() == kMinFrame + pl.size());
        FrameParser p;
        CHECK(p.feed(f) == f.size());
        const Parsed r = next(p);
        CHECK(r.err == ParseError::None);
        CHECK(r.h == FrameHeader{static_cast<std::uint32_t>(f.size()), t, kProtocolVersion, seq});
        CHECK(r.payload == pl);
        CHECK(next(p).err == ParseError::NeedMore);
        CHECK(p.buffered() == 0);
        ++seq;
    }
}

TEST_CASE("layout: little endian header and CRC32C over type..payload") {
    const Bytes f = frame(MsgType::Heartbeat, 0x0102030405060708ULL, {});
    REQUIRE(f.size() == 20);
    const unsigned want[16] = {20, 0, 0, 0, 6, 0, 1, 0, 8, 7, 6, 5, 4, 3, 2, 1};
    for (int i = 0; i < 16; ++i) CHECK(static_cast<unsigned>(f[static_cast<std::size_t>(i)]) == want[i]);
    CHECK(core::load_le32(f.data() + 16) == core::crc32c({f.data() + 4, 12}));
}

TEST_CASE("fatal errors: TooShort, TooLong, BadCrc, BadVersion") {
    struct Case {
        ParseError want;
        Bytes bytes;
    };
    std::vector<Case> cases;
    for (const std::uint32_t len : {0u, 19u}) {
        Bytes b(4);
        core::store_le32(b.data(), len);
        cases.push_back({ParseError::TooShort, b});
    }
    for (const std::uint32_t len : {static_cast<std::uint32_t>(kMaxFrame) + 1, 0xFFFFFFFFu}) {
        Bytes b(4);
        core::store_le32(b.data(), len);
        cases.push_back({ParseError::TooLong, b});
    }
    Bytes bad = frame(MsgType::NewOrder, 1);
    bad[20] ^= std::byte{1};
    cases.push_back({ParseError::BadCrc, bad});
    cases.push_back({ParseError::BadVersion, frame(MsgType::Heartbeat, 1, {}, 2)});

    for (const Case& c : cases) {
        FrameParser p;
        p.feed(c.bytes);
        CHECK(next(p).err == c.want);
        CHECK(is_fatal(c.want));
        CHECK(p.failed());
        CHECK(p.buffered() == 0);
        // Sticky: further input is discarded and the error repeats.
        const Bytes good = frame(MsgType::Heartbeat, 2);
        CHECK(p.feed(good) == good.size());
        CHECK(p.buffered() == 0);
        CHECK(next(p).err == c.want);
    }
}

TEST_CASE("per-frame errors: UnknownType and BadPayload consume one frame and parsing continues") {
    Bytes stream = frame(static_cast<MsgType>(999), 1, Bytes(3, std::byte{7}));
    append(stream, frame(MsgType::Heartbeat, 2, Bytes(1)));  // a heartbeat has no payload
    append(stream, frame(MsgType::MarketData, 3, {}));       // market data may not be empty
    append(stream, frame(MsgType::Heartbeat, 4));
    FrameParser p;
    p.feed(stream);
    Parsed r = next(p);
    CHECK(r.err == ParseError::UnknownType);
    CHECK(r.h.seq == 1);
    CHECK(r.payload.size() == 3);
    r = next(p);
    CHECK(r.err == ParseError::BadPayload);
    CHECK(r.h.seq == 2);
    CHECK(next(p).err == ParseError::BadPayload);
    r = next(p);
    CHECK(r.err == ParseError::None);
    CHECK(r.h.seq == 4);
    CHECK_FALSE(p.failed());
}

TEST_CASE("incomplete frames need more; the buffer never exceeds kMaxFrame + 64 KiB") {
    FrameParser p;
    const Bytes big = frame(static_cast<MsgType>(999), 1, Bytes(kMaxFrame - kMinFrame));
    REQUIRE(big.size() == kMaxFrame);
    std::size_t off = 0;
    while (off < big.size()) {
        const std::size_t n = std::min(kReadChunk, big.size() - off);
        CHECK(p.feed({big.data() + off, n}) == n);
        off += n;
        CHECK(p.capacity() <= FrameParser::kMaxBuffer);
        CHECK(next(p).err == (off < big.size() ? ParseError::NeedMore : ParseError::UnknownType));
    }
    CHECK(p.buffered() == 0);
    Bytes out;
    CHECK(encode_frame(MsgType::MarketData, 1, 1, Bytes(kMaxFrame - kMinFrame + 1), out) == 0);
    CHECK(out.empty());

    // A caller that never drains gets partial acceptance instead of unbounded growth.
    FrameParser q;
    const Bytes junk = frame(MsgType::Heartbeat, 1);
    Bytes many;
    while (many.size() < 2 * FrameParser::kMaxBuffer) append(many, junk);
    const std::size_t took = q.feed(many);
    CHECK(took == FrameParser::kMaxBuffer);
    CHECK(q.buffered() == FrameParser::kMaxBuffer);
    CHECK(q.capacity() <= FrameParser::kMaxBuffer);
    CHECK(q.feed({many.data() + took, 100}) == 0);
    CHECK(next(q).err == ParseError::None);
    CHECK(q.feed({many.data() + took, 100}) == 20);
}

TEST_CASE("a corrupted frame is never returned: every single-byte change is caught") {
    const Bytes good = frame(MsgType::NewOrder, 5);
    for (std::size_t i = 4; i < good.size(); ++i) {
        Bytes bad = good;
        bad[i] ^= std::byte{0x40};
        FrameParser p;
        p.feed(bad);
        CHECK(next(p).err == ParseError::BadCrc);
    }
    Bytes v = good;
    v[6] = std::byte{9};
    recrc(v);
    FrameParser p;
    p.feed(v);
    CHECK(next(p).err == ParseError::BadVersion);
}
