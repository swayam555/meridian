// Segment rolling: exact roll rule, seamless reading across segments, a concurrent live reader.
#include <qc/test.hpp>

#include <atomic>
#include <thread>

#include "jtest.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

namespace {
Options opts(const std::string& dir, std::uint64_t seg, bool msync = false) {
    Options o;
    o.dir = dir;
    o.segment_bytes = seg;
    o.msync_on_roll = msync;
    return o;
}
}  // namespace

TEST_CASE("roll: 64 KiB segments, 1e4 records: segment layout equals an independent simulation, reading is seamless") {
    for (const bool msync : {false, true}) {
        TmpDir d("roll_main");
        constexpr int kN = 10000;
        auto rs = make_stream(4, 0, RngPurpose::TestData);
        std::vector<std::size_t> sizes(kN + 1);
        for (auto& s : sizes) s = static_cast<std::size_t>(rs.uniform_int(0, 500));
        const auto recs = write_many(opts(d.path, 64 * 1024, msync), kN, [&](int i) { return sizes[static_cast<std::size_t>(i)]; });
        REQUIRE(recs.size() == kN);
        const std::size_t nseg = recs.back().segment + 1;
        CHECK(nseg >= 20);  // ~10^4 x ~300 B / 64 KiB: "several segments"
        const auto segs = list_segments(d.path);
        REQUIRE(segs.size() == nseg);
        // first_seq of each segment = first record whose simulated segment index changed
        std::size_t si = 0;
        for (int i = 1; i <= kN; ++i) {
            const Rec& r = recs[static_cast<std::size_t>(i - 1)];
            if (r.segment != si || i == 1) {
                if (i != 1) ++si;
                REQUIRE(segs[si].first_seq == static_cast<Seq>(i));
            }
        }
        for (std::size_t s = 0; s < nseg; ++s) {
            const Bytes b = read_file(segs[s].path);
            CHECK(b.size() == 64 * 1024);
            SegmentHeader h;
            REQUIRE(decode_segment_header(b.data(), h));
            CHECK(h.seg_no == s);
            CHECK(h.first_seq == segs[s].first_seq);
            CHECK(h.capacity == 64 * 1024);
        }
        std::vector<Seq> seqs;
        const auto got = read_all(d.path, &seqs);
        REQUIRE(got.size() == kN);
        bool ok = true;
        for (int i = 0; i < kN; ++i)
            ok = ok && seqs[static_cast<std::size_t>(i)] == static_cast<Seq>(i + 1) &&
                 got[static_cast<std::size_t>(i)].payload == recs[static_cast<std::size_t>(i)].payload;
        CHECK(ok);
        auto r = Reader::open(d.path);
        CHECK(r->first_seq() == 1);
        CHECK(r->last_seq() == kN);
        const RecoveryReport rep = verify(d.path);
        CHECK(rep.segments == nseg);
        CHECK(rep.records == kN);
        CHECK(rep.truncated_bytes == 0);
    }
}

TEST_CASE("roll boundary: a record that fits exactly stays, the next one that does not fit rolls") {
    TmpDir d("roll_edge");
    // usable bytes per 4096-byte segment = 4032; payload 1984 -> record 2016, two fill a segment exactly
    const auto recs = write_many(opts(d.path, 4096), 5, [](int) { return std::size_t{1984}; });
    REQUIRE(recs.size() == 5);
    CHECK(recs[0].segment == 0);
    CHECK(recs[1].segment == 0);
    CHECK(recs[1].offset == 64 + 2016);
    CHECK(recs[2].segment == 1);
    CHECK(recs[4].segment == 2);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() == 3);
    CHECK(segs[0].first_seq == 1);
    CHECK(segs[1].first_seq == 3);
    CHECK(segs[2].first_seq == 5);
    // one byte more payload (1985 -> 2024): 64 + 2016 + 2024 > 4096, so the second record rolls
    TmpDir e("roll_edge2");
    const auto r2 = write_many(opts(e.path, 4096), 3, [](int i) { return i == 1 ? std::size_t{1984} : std::size_t{1985}; });
    REQUIRE(r2.size() == 3);
    CHECK(r2[0].segment == 0);
    CHECK(r2[1].segment == 1);
    CHECK(r2[2].segment == 2);
    // a record exactly as large as a segment's usable space: one record per segment
    TmpDir f("roll_edge3");
    const auto r3 = write_many(opts(f.path, 4096), 3, [](int) { return std::size_t{4000}; });
    REQUIRE(r3.size() == 3);
    CHECK(list_segments(f.path).size() == 3);
    auto rd = Reader::open(f.path);
    RecordView v;
    for (Seq s = 1; s <= 3; ++s) {
        REQUIRE(rd->next(v));
        CHECK(v.seq == s);
        CHECK(v.payload.size() == 4000);
    }
    CHECK_FALSE(rd->next(v));
}

TEST_CASE("reopening when the tail segment is exactly full rolls on the next append") {
    TmpDir d("roll_full");
    REQUIRE(write_many(opts(d.path, 4096), 2, [](int) { return std::size_t{1984}; }).size() == 2);
    REQUIRE(list_segments(d.path).size() == 1);
    auto w = Writer::open(opts(d.path, 4096));
    REQUIRE(w.has_value());
    CHECK(w->next_seq() == 3);
    CHECK(w->append(1, 1, 0, sp(payload_for_seq(3, 8))) == 3);
    CHECK(list_segments(d.path).size() == 2);
    CHECK(list_segments(d.path)[1].first_seq == 3);
    w.reset();
    CHECK(read_all(d.path).size() == 3);
}

TEST_CASE("reopening with a different segment_bytes keeps old segments and uses the new size for new ones") {
    TmpDir d("roll_resize");
    REQUIRE(write_many(opts(d.path, 4096), 10, [](int) { return std::size_t{500}; }).size() == 10);
    const auto before = list_segments(d.path).size();
    {
        auto w = Writer::open(opts(d.path, 8192));
        REQUIRE(w.has_value());
        for (Seq s = 11; s <= 60; ++s) CHECK(w->append(1, 1, 0, sp(payload_for_seq(s, 500))) == s);
    }
    const auto segs = list_segments(d.path);
    CHECK(segs.size() > before);
    CHECK(fs::file_size(segs.front().path) == 4096);
    CHECK(fs::file_size(segs.back().path) == 8192);
    const auto all = read_all(d.path);
    REQUIRE(all.size() == 60);
    CHECK(all[59].payload == payload_for_seq(60, 500));
}

TEST_CASE("live reader thread follows a writer across segment rolls") {
    TmpDir d("roll_live");
#ifdef MERIDIAN_TSAN
    constexpr int kN = 4000;
#else
    constexpr int kN = 30000;
#endif
    Options o = opts(d.path, 8192);
    auto w = Writer::open(o);
    REQUIRE(w.has_value());
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    std::atomic<bool> done{false};
    std::thread t([&] {
        for (int i = 1; i <= kN; ++i) w->append(1, 1, i, sp(payload_for_seq(static_cast<Seq>(i), static_cast<std::size_t>(i % 211))));
        done.store(true, std::memory_order_release);
    });
    int got = 0, bad = 0;
    RecordView v;
    for (;;) {
        const bool fin = done.load(std::memory_order_acquire);  // read before the drain: nothing can be missed
        while (r->next(v)) {
            ++got;
            const Bytes want = payload_for_seq(static_cast<Seq>(got), static_cast<std::size_t>(got % 211));
            if (v.seq != static_cast<Seq>(got) || v.ts != got || v.payload.size() != want.size() ||
                !std::equal(v.payload.begin(), v.payload.end(), want.begin()))
                ++bad;
        }
        if (fin) break;
        std::this_thread::yield();
    }
    t.join();
    CHECK(got == kN);
    CHECK(bad == 0);
}
