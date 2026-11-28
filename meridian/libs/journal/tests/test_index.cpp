// Sparse index: content, rebuild after loss or damage, seek() equals a linear scan.
#include <qc/test.hpp>

#include <cstring>

#include "jtest.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

namespace {
Options opts(const std::string& dir, std::uint32_t every, std::uint64_t seg = 1 << 15) {
    Options o;
    o.dir = dir;
    o.segment_bytes = seg;
    o.index_every = every;
    return o;
}
}  // namespace

TEST_CASE("index entries are (seq, offset) for every index_every-th record of each segment") {
    TmpDir d("idx_content");
    constexpr int kN = 2000;
    const auto recs = write_many(opts(d.path, 100), kN, [](int i) { return static_cast<std::size_t>(i % 150); });
    REQUIRE(recs.size() == kN);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() >= 3);
    for (std::size_t s = 0; s < segs.size(); ++s) {
        std::vector<IndexEntry> want;
        std::uint64_t k = 0;
        for (const Rec& r : recs) {
            if (r.segment != s) continue;
            if (k++ % 100 == 0) want.push_back({static_cast<std::uint64_t>(&r - recs.data()) + 1, r.offset});
        }
        CHECK(read_index(index_path_for(segs[s].path)) == want);
    }
}

TEST_CASE("missing .idx is rebuilt by recovery with index_rebuilt = true and the same content") {
    TmpDir d("idx_rebuild");
    REQUIRE(write_many(opts(d.path, 64), 1500, [](int i) { return static_cast<std::size_t>(i % 120); }).size() == 1500);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() >= 2);
    std::vector<std::vector<IndexEntry>> orig;
    for (const auto& s : segs) orig.push_back(read_index(index_path_for(s.path)));
    for (const auto& s : segs) fs::remove(index_path_for(s.path));
    RecoveryReport rep;
    {
        auto w = Writer::open(opts(d.path, 64), &rep);
        REQUIRE(w.has_value());
        CHECK(w->next_seq() == 1501);
    }
    CHECK(rep.index_rebuilt);
    CHECK(rep.records == 1500);
    for (std::size_t i = 0; i < segs.size(); ++i) CHECK(read_index(index_path_for(segs[i].path)) == orig[i]);
    // second open: nothing to rebuild
    RecoveryReport rep2;
    { auto w = Writer::open(opts(d.path, 64), &rep2); REQUIRE(w.has_value()); }
    CHECK_FALSE(rep2.index_rebuilt);
}

TEST_CASE("an index entry that points at the wrong seq triggers a rebuild; a shorter index too") {
    TmpDir d("idx_wrong");
    REQUIRE(write_many(opts(d.path, 50), 400, [](int) { return std::size_t{30}; }).size() == 400);
    const auto segs = list_segments(d.path);
    const std::string ip = index_path_for(segs[0].path);
    const auto good = read_index(ip);
    REQUIRE(good.size() >= 3);
    {
        auto bad = good;
        bad[2].seq += 1;
        REQUIRE(write_index(ip, bad));
        CHECK(verify(d.path).index_rebuilt);
        CHECK(recover(d.path).index_rebuilt);
        CHECK(read_index(ip) == good);
    }
    {
        auto bad = good;
        bad[1].offset += 8;
        REQUIRE(write_index(ip, bad));
        CHECK(recover(d.path).index_rebuilt);
        CHECK(read_index(ip) == good);
    }
    {
        auto shorter = good;
        shorter.pop_back();
        REQUIRE(write_index(ip, shorter));
        CHECK(recover(d.path).index_rebuilt);
        CHECK(read_index(ip) == good);
    }
    CHECK_FALSE(recover(d.path).index_rebuilt);
}

TEST_CASE("seek(seq) for 1000 random seqs equals a linear scan, with a good, a missing and a damaged index") {
    TmpDir d("idx_seek");
    constexpr int kN = 5000;
    auto rs = make_stream(5, 0, RngPurpose::TestData);
    std::vector<std::size_t> sizes(kN + 1);
    for (auto& s : sizes) s = static_cast<std::size_t>(rs.uniform_int(0, 200));
    const auto recs = write_many(opts(d.path, 64), kN, [&](int i) { return sizes[static_cast<std::size_t>(i)]; });
    REQUIRE(recs.size() == kN);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() >= 5);
    // linear scan reference: (seq -> payload) straight from the reader without seek
    std::vector<Seq> seqs;
    const auto linear = read_all(d.path, &seqs);
    REQUIRE(linear.size() == kN);

    for (int variant = 0; variant < 3; ++variant) {
        if (variant == 1)
            for (const auto& s : segs) fs::remove(index_path_for(s.path));
        if (variant == 2)
            for (const auto& s : segs) {  // garbage entries: wrong offsets, wrong seqs, absurd values
                std::vector<IndexEntry> junk{{s.first_seq, 12345678}, {s.first_seq + 10, 8}, {s.first_seq + 20, 3}, {s.first_seq + 30, 64}};
                write_index(index_path_for(s.path), junk);
            }
        auto r = Reader::open(d.path);
        REQUIRE(r.has_value());
        auto q = make_stream(5, 1 + static_cast<std::uint64_t>(variant), RngPurpose::TestData);
        int mismatches = 0;
        for (int i = 0; i < 1000; ++i) {
            const auto seq = static_cast<Seq>(q.uniform_int(1, kN));
            RecordView v;
            if (!r->seek(seq) || !r->next(v) || v.seq != seq ||
                Bytes(v.payload.begin(), v.payload.end()) != linear[seq - 1].payload || v.ts != linear[seq - 1].ts)
                ++mismatches;
        }
        CHECK(mismatches == 0);
    }
    auto r = Reader::open(d.path);
    // boundaries and absent seqs
    RecordView v;
    for (const Seq s : {Seq{1}, Seq{kN}, segs[1].first_seq, segs[1].first_seq - 1, segs.back().first_seq}) {
        REQUIRE(r->seek(s));
        REQUIRE(r->next(v));
        CHECK(v.seq == s);
    }
    CHECK_FALSE(r->seek(0));
    CHECK_FALSE(r->seek(kN + 1));
    CHECK_FALSE(r->seek(1u << 30));
    // after seek, next() continues in order across segment boundaries
    REQUIRE(r->seek(segs[2].first_seq - 3));
    for (Seq s = segs[2].first_seq - 3; s < segs[2].first_seq + 3; ++s) {
        REQUIRE(r->next(v));
        CHECK(v.seq == s);
    }
    r->rewind();
    REQUIRE(r->next(v));
    CHECK(v.seq == 1);
}

TEST_CASE("reopening with another index_every: the tail keeps its spacing, new segments use the new one") {
    TmpDir d("idx_respace");
    REQUIRE(write_many(opts(d.path, 10, 4096), 20, [](int) { return std::size_t{100}; }).size() == 20);
    {
        auto w = Writer::open(opts(d.path, 5, 4096));
        REQUIRE(w.has_value());
        for (Seq s = 21; s <= 80; ++s) CHECK(w->append(1, 1, 0, sp(payload_for_seq(s, 100))) == s);
    }
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() == 3);  // 136 B records, 29 per 4032 usable bytes
    const auto first = read_index(index_path_for(segs[0].path)), second = read_index(index_path_for(segs[1].path));
    REQUIRE(first.size() == 3);
    CHECK(first[1].seq == 11);
    REQUIRE(second.size() == 6);
    CHECK(second[1].seq == segs[1].first_seq + 5);
    CHECK_FALSE(verify(d.path).index_rebuilt);
}

TEST_CASE("last_seq uses the index and agrees with the record count") {
    TmpDir d("idx_last");
    REQUIRE(write_many(opts(d.path, 10), 777, [](int) { return std::size_t{25}; }).size() == 777);
    auto r = Reader::open(d.path);
    CHECK(r->last_seq() == 777);
    for (const auto& s : list_segments(d.path)) fs::remove(index_path_for(s.path));
    CHECK(r->last_seq() == 777);
}
