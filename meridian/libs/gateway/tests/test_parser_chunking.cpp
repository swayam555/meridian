// P-10: any chunking of a byte stream yields the same frame sequence (500 seeded streams, chunks 1..4096).
#include <qc/test.hpp>

#include <algorithm>
#include <string>

#include "gw_gen.hpp"
#include "meridian/testing/prop.hpp"

using namespace gwtest;

namespace {
struct Rec {
    ParseError err;
    FrameHeader h;
    Bytes payload;
    friend bool operator==(const Rec&, const Rec&) = default;
};
struct Stream {
    Bytes bytes;
    std::vector<Rec> want;
    std::uint64_t chunk_seed = 0;
    int style = 0;  // 0: 1..4096, 1: 1..24, 2: always 1 byte
};

Stream gen(qc::RngStream& r, int size) {
    Stream s;
    for (int i = 0; i < size; ++i) {
        MsgType t = kAllTypes[r.uniform_int(0, 17)];
        Bytes pl;
        const int kind = static_cast<int>(r.uniform_int(0, 19));
        if (kind == 0) t = static_cast<MsgType>(900), pl.resize(static_cast<std::size_t>(r.uniform_int(0, 6000)));
        else if (t == MsgType::MarketData) pl.resize(static_cast<std::size_t>(r.uniform_int(1, 50)));
        else pl = sample_payload(t);
        for (auto& b : pl) b = static_cast<std::byte>(r.next_u32() & 0xFFu);
        const Seq seq = static_cast<Seq>(i) + 1;
        const Bytes f = frame(t, seq, pl);
        append(s.bytes, f);
        s.want.push_back({kind == 0 ? ParseError::UnknownType : ParseError::None,
                          {static_cast<std::uint32_t>(f.size()), t, kProtocolVersion, seq}, pl});
    }
    s.chunk_seed = r.next_u32();
    s.style = static_cast<int>(r.uniform_int(0, 5));
    if (s.style > 2 || (s.style == 2 && s.bytes.size() > 20'000)) s.style = 0;
    return s;
}

bool prop(const Stream& s, std::string& why) {
    auto r = core::make_stream(s.chunk_seed, 0, core::RngPurpose::TestData);
    FrameParser p;
    std::vector<Rec> got;
    std::size_t off = 0;
    while (off < s.bytes.size()) {
        const std::int64_t hi = s.style == 0 ? 4096 : s.style == 1 ? 24 : 1;
        const std::size_t n = std::min(static_cast<std::size_t>(r.uniform_int(1, hi)), s.bytes.size() - off);
        if (p.feed({s.bytes.data() + off, n}) != n) return why = "feed refused bytes", false;
        off += n;
        for (;;) {
            Rec rec{};
            std::span<const std::byte> pl;
            rec.err = p.next(rec.h, pl);
            if (rec.err == ParseError::NeedMore) break;
            if (is_fatal(rec.err)) return why = to_string(rec.err), false;
            rec.payload.assign(pl.begin(), pl.end());
            got.push_back(std::move(rec));
        }
    }
    if (p.buffered() != 0) return why = "bytes left over", false;
    if (got != s.want) return why = "frame sequence differs", false;
    return true;
}
}  // namespace

TEST_CASE("P-10: 500 seeded streams of 1..200 frames in random chunk sizes parse identically") {
    CHECK(meridian::testing::for_all<Stream>("chunking", 1010, 500, 200, gen, prop, [](const Stream& s) {
        return std::to_string(s.want.size()) + " frames, style " + std::to_string(s.style);
    }));
}

TEST_CASE("byte-at-a-time over a stream with every message type") {
    Stream s;
    Seq seq = 1;
    for (const MsgType t : kAllTypes) {
        const Bytes pl = sample_payload(t);
        const Bytes f = frame(t, seq, pl);
        append(s.bytes, f);
        s.want.push_back({ParseError::None, {static_cast<std::uint32_t>(f.size()), t, kProtocolVersion, seq++}, pl});
    }
    s.style = 2;
    std::string why;
    CHECK_MESSAGE(prop(s, why), why);
}
