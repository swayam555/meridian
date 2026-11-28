// Writer + Reader: round trip, single writer, reopen, validation of arguments, live reading.
#include <qc/test.hpp>

#include <cstring>

#include "jtest.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/writer.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

TEST_CASE("round trip: 1e5 records, payload sizes 0..4096, read back byte-identical with seq 1..n") {
    TmpDir d("wr_round");
    constexpr int kN = 100000;
    Options o;
    o.dir = d.path;  // default 64 MiB segments: ~3 segments for ~200 MB
    {
        auto w = Writer::open(o);
        REQUIRE(w.has_value());
        auto rs = make_stream(1, 1, RngPurpose::TestData);
        for (int i = 1; i <= kN; ++i) {
            const auto n = static_cast<std::size_t>(rs.uniform_int(0, 4096));
            const Bytes pl = payload_of(rs, n);
            const Seq s = w->append(static_cast<std::uint16_t>(i % 7 + 1), static_cast<std::uint16_t>(i % 3 + 1), i * 10ll, sp(pl));
            REQUIRE(s == static_cast<Seq>(i));
        }
        CHECK(w->next_seq() == kN + 1);
    }
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    CHECK(r->first_seq() == 1);
    CHECK(r->last_seq() == kN);
    auto rs = make_stream(1, 1, RngPurpose::TestData);  // identical stream: regenerate instead of storing 200 MB
    RecordView v;
    int i = 0, bad = 0;
    while (r->next(v)) {
        ++i;
        const auto n = static_cast<std::size_t>(rs.uniform_int(0, 4096));
        const Bytes pl = payload_of(rs, n);
        if (v.seq != static_cast<Seq>(i) || v.type != i % 7 + 1 || v.ver != i % 3 + 1 || v.ts != i * 10ll ||
            v.payload.size() != n || (n != 0 && std::memcmp(v.payload.data(), pl.data(), n) != 0))
            ++bad;
    }
    CHECK(i == kN);
    CHECK(bad == 0);
    CHECK(files_with(d.path, ".mjl").size() >= 2);
}

TEST_CASE("single writer: a second open on the same directory returns nullopt") {
    TmpDir d("wr_single");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 1 << 16;
    auto a = Writer::open(o);
    REQUIRE(a.has_value());
    CHECK_FALSE(Writer::open(o).has_value());
    CHECK_FALSE(Writer::open(o).has_value());
    CHECK_THROWS(recover(d.path));  // recovery would race the live writer
    a.reset();                       // lock released
    CHECK(Writer::open(o).has_value());
}

TEST_CASE("reopen continues the sequence and keeps earlier records") {
    TmpDir d("wr_reopen");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 1 << 16;
    RecoveryReport rep;
    for (int round = 0; round < 4; ++round) {
        auto w = Writer::open(o, &rep);
        REQUIRE(w.has_value());
        CHECK(rep.records == static_cast<std::uint64_t>(round * 25));
        CHECK(rep.truncated_bytes == 0);
        CHECK_FALSE(rep.had_torn_tail);
        CHECK_FALSE(rep.had_crc_error);
        CHECK_FALSE(rep.index_rebuilt);
        CHECK(w->next_seq() == static_cast<Seq>(round * 25 + 1));
        for (int i = 0; i < 25; ++i) {
            const Seq s = static_cast<Seq>(round * 25 + i + 1);
            const Bytes pl = payload_for_seq(s, s % 50);
            CHECK(w->append(1, 1, static_cast<Ts>(s), sp(pl)) == s);
        }
    }
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    RecordView v;
    Seq want = 1;
    while (r->next(v)) {
        CHECK(v.seq == want);
        CHECK(v.payload.size() == want % 50);
        CHECK(Bytes(v.payload.begin(), v.payload.end()) == payload_for_seq(want, want % 50));
        ++want;
    }
    CHECK(want == 101);
}

TEST_CASE("argument checks: ver 0 throws, oversized records are rejected, tiny segments refused") {
    TmpDir d("wr_args");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 4096;
    auto w = Writer::open(o);
    REQUIRE(w.has_value());
    const Bytes pl(10, std::byte{1});
    CHECK_THROWS_AS(w->append(1, 0, 0, sp(pl)), std::invalid_argument);
    CHECK(w->next_seq() == 1);  // the failed call consumed no seq
    CHECK(w->append(1, 1, 0, sp(Bytes(4001))) == 0);  // 32 + 4008 > 4096 - 64
    CHECK(w->next_seq() == 1);
    CHECK(w->append(1, 1, 0, sp(Bytes(4000))) == 1);  // 32 + 4000 == 4096 - 64: fits exactly
    Options tiny = o;
    tiny.dir = d.path + "/tiny";
    tiny.segment_bytes = 64;
    CHECK_THROWS_AS(Writer::open(tiny), std::invalid_argument);
}

TEST_CASE("Reader on a missing directory is nullopt; on an empty one it is an empty journal") {
    TmpDir d("wr_empty");
    CHECK_FALSE(Reader::open(d.path + "/nope").has_value());
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    RecordView v;
    CHECK_FALSE(r->next(v));
    CHECK(r->first_seq() == 0);
    CHECK(r->last_seq() == 0);
    CHECK_FALSE(r->seek(1));
    // A writer that appends nothing leaves a valid empty journal.
    Options o;
    o.dir = d.path + "/j";
    o.segment_bytes = 4096;
    { auto w = Writer::open(o); REQUIRE(w.has_value()); }
    auto r2 = Reader::open(o.dir);
    REQUIRE(r2.has_value());
    CHECK_FALSE(r2->next(v));
    CHECK(r2->first_seq() == 1);
    CHECK(r2->last_seq() == 0);
}

TEST_CASE("a Reader opened before the appends sees them afterwards, including across a roll") {
    TmpDir d("wr_live");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 1024;
    auto w = Writer::open(o);
    REQUIRE(w.has_value());
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    RecordView v;
    CHECK_FALSE(r->next(v));
    Seq want = 1;
    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 7; ++i) {
            const Seq s = w->append(1, 1, 0, sp(payload_for_seq(want + static_cast<Seq>(i), 100)));
            CHECK(s == want + static_cast<Seq>(i));
        }
        for (int i = 0; i < 7; ++i) {
            REQUIRE(r->next(v));
            CHECK(v.seq == want);
            CHECK(Bytes(v.payload.begin(), v.payload.end()) == payload_for_seq(want, 100));
            ++want;
        }
        CHECK_FALSE(r->next(v));
    }
    CHECK(files_with(d.path, ".mjl").size() > 3);
}

TEST_CASE("zero-length payloads survive a restart") {
    TmpDir d("wr_zero");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 4096;
    {
        auto w = Writer::open(o);
        for (int i = 0; i < 5; ++i) CHECK(w->append(2, 1, i, {}) == static_cast<Seq>(i + 1));
    }
    RecoveryReport rep;
    auto w = Writer::open(o, &rep);
    REQUIRE(w.has_value());
    CHECK(rep.records == 5);  // records with clen == 1 (payload 0) are real records, not uncommitted space
    CHECK(rep.last_seq == 5);
    CHECK(w->next_seq() == 6);
}
