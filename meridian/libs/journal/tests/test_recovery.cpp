// Recovery: torn tails, CRC failures, orphans, bad headers, seq gaps, truncated files, idempotence.
#include <qc/test.hpp>

#include <cstring>

#include "jtest.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

namespace {
Options opts(const std::string& dir, std::uint64_t seg = 1 << 16) {
    Options o;
    o.dir = dir;
    o.segment_bytes = seg;
    return o;
}
bool same_report(const RecoveryReport& a, const RecoveryReport& b) {
    return a.segments == b.segments && a.records == b.records && a.last_seq == b.last_seq &&
           a.truncated_bytes == b.truncated_bytes && a.had_torn_tail == b.had_torn_tail &&
           a.had_crc_error == b.had_crc_error && a.index_rebuilt == b.index_rebuilt && a.orphaned == b.orphaned;
}
bool prefix_of(const std::vector<Rec>& got, const std::vector<Rec>& all, std::size_t n) {
    if (got.size() != n) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (got[i].payload != all[i].payload || got[i].ts != all[i].ts || got[i].type != all[i].type) return false;
    return true;
}
std::vector<Bytes> dir_image(const std::string& dir) {
    std::vector<Bytes> v;
    for (const auto& f : files_with(dir, "")) v.push_back(read_file(f));
    return v;
}
void flip_payload_bit(const std::string& seg_path, std::uint64_t rec_off, std::size_t byte_in_payload, int bit) {
    Bytes b = read_file(seg_path);
    b[rec_off + 32 + byte_in_payload] ^= static_cast<std::byte>(1 << bit);
    write_file(seg_path, b);
}
std::string seg_path(const std::string& dir, Seq first) { return dir + "/" + segment_file_name(first); }
}  // namespace

TEST_CASE("clean journal: recovery is a no-op and a second recovery is identical") {
    TmpDir d("rec_clean");
    const auto recs = write_many(opts(d.path), 300, [](int i) { return static_cast<std::size_t>(i % 90); });
    REQUIRE(recs.size() == 300);
    const auto before = dir_image(d.path);
    const RecoveryReport r = recover(d.path);
    CHECK(r.records == 300);
    CHECK(r.last_seq == 300);
    CHECK(r.segments == 1);
    CHECK(r.truncated_bytes == 0);
    CHECK_FALSE(r.had_torn_tail);
    CHECK_FALSE(r.had_crc_error);
    CHECK_FALSE(r.index_rebuilt);
    CHECK(r.orphaned == 0);
    CHECK(dir_image(d.path) == before);  // nothing was modified
    CHECK(same_report(recover(d.path), r));
}

TEST_CASE("missing or empty directory recovers to an empty report") {
    TmpDir d("rec_none");
    const RecoveryReport a = recover(d.path + "/does-not-exist");
    CHECK(a.segments == 0);
    CHECK(a.records == 0);
    const RecoveryReport b = recover(d.path);
    CHECK(b.segments == 0);
    CHECK(b.last_seq == 0);
    CHECK(b.truncated_bytes == 0);
}

TEST_CASE("torn tail: 500 cut points inside the last record keep exactly the earlier records") {
    TmpDir d("rec_torn");
    TmpDir work("rec_torn_work");
    constexpr int kN = 20;
    const auto recs = write_many(opts(d.path), kN, [](int i) { return static_cast<std::size_t>(1 + (i * 37) % 200); });
    REQUIRE(recs.size() == kN);
    const Rec& last = recs.back();
    const std::uint64_t off = last.offset, plen = last.payload.size();
    const std::string seg = seg_path(work.path, 1);
    int torn = 0, crc = 0;
    for (int t = 0; t < 500; ++t) {
        copy_dir(d.path, work.path);
        auto rs = make_stream(2, static_cast<std::uint64_t>(t), RngPurpose::TestData);
        Bytes b = read_file(seg);
        const int mode = t % 3;
        if (mode == 0) {  // the commit store never happened (or was lost): clen == 0, body intact
            std::memset(b.data() + off, 0, 4);
        } else if (mode == 1) {  // payload bytes after the length are wrong
            const auto at = static_cast<std::size_t>(rs.uniform_int(0, static_cast<std::int64_t>(plen) - 1));
            b[off + 32 + at] ^= static_cast<std::byte>(1 << rs.uniform_int(0, 7));
        } else {  // everything from a random cut point to the end of the record was never persisted
            // cut >= 1: with cut == 0 nothing of the record exists and the journal is simply clean
            const auto cut = static_cast<std::size_t>(rs.uniform_int(1, static_cast<std::int64_t>(32 + plen) - 1));
            std::memset(b.data() + off + cut, 0, record_bytes(plen) - cut);
        }
        write_file(seg, b);

        const RecoveryReport dry = verify(work.path);
        const RecoveryReport rep = recover(work.path);
        REQUIRE(rep.records == kN - 1);
        CHECK(rep.last_seq == kN - 1);
        CHECK(rep.segments == 1);
        CHECK(rep.truncated_bytes > 0);
        CHECK(same_report(dry, rep));
        if (mode == 0) { CHECK(rep.had_torn_tail); CHECK_FALSE(rep.had_crc_error); }
        if (mode == 1) { CHECK(rep.had_crc_error); CHECK_FALSE(rep.had_torn_tail); }
        if (mode == 2) CHECK((rep.had_torn_tail || rep.had_crc_error));
        torn += rep.had_torn_tail;
        crc += rep.had_crc_error;
        // the tail from the bad record on is zeroed
        const Bytes after = read_file(seg);
        bool zeros = true;
        for (std::size_t i = off; i < after.size(); ++i) zeros = zeros && after[i] == std::byte{0};
        CHECK(zeros);
        CHECK(prefix_of(read_all(work.path), recs, kN - 1));
        // a second recovery has nothing left to do, and the next append continues the sequence
        const RecoveryReport again = recover(work.path);
        CHECK(again.truncated_bytes == 0);
        CHECK_FALSE(again.had_torn_tail);
        CHECK_FALSE(again.had_crc_error);
        CHECK(again.records == kN - 1);
        {
            auto w = Writer::open(opts(work.path));
            REQUIRE(w.has_value());
            CHECK(w->next_seq() == kN);
            const Bytes pl = payload_for_seq(kN, 33);
            CHECK(w->append(1, 1, kN, sp(pl)) == kN);
        }
        const auto all = read_all(work.path);
        REQUIRE(all.size() == kN);
        CHECK(all.back().payload == payload_for_seq(kN, 33));
    }
    MESSAGE("torn-tail classifications: torn=" << torn << " crc=" << crc);
}

TEST_CASE("crc corruption: one flipped payload bit truncates at that record, later segments are orphaned") {
    TmpDir d("rec_crc");
    TmpDir work("rec_crc_work");
    constexpr int kN = 242;  // 1000-byte payloads, 63 records per 64 KiB segment: 4 segments
    const auto recs = write_many(opts(d.path), kN, [](int) { return std::size_t{1000}; });
    REQUIRE(recs.size() == kN);
    REQUIRE(recs.back().segment == 3);
    for (const int k : {1, 2, 62, 63, 64, 65, 100, 126, 127, 128, 200, 242}) {
        copy_dir(d.path, work.path);
        const Rec& bad = recs[static_cast<std::size_t>(k - 1)];
        const std::size_t first_seq_of_seg = [&] {
            std::size_t f = 1;
            for (int i = 1; i <= kN; ++i)
                if (recs[static_cast<std::size_t>(i - 1)].segment == bad.segment) { f = static_cast<std::size_t>(i); break; }
            return f;
        }();
        flip_payload_bit(seg_path(work.path, first_seq_of_seg), bad.offset, 500, k % 8);
        const auto image = dir_image(work.path);
        const RecoveryReport dry = verify(work.path);
        CHECK(dir_image(work.path) == image);  // the dry run modified nothing
        const RecoveryReport rep = recover(work.path);
        CHECK(same_report(dry, rep));
        CHECK(rep.records == static_cast<std::uint64_t>(k - 1));
        CHECK(rep.last_seq == static_cast<Seq>(k - 1));
        CHECK(rep.had_crc_error);
        CHECK_FALSE(rep.had_torn_tail);
        CHECK(rep.truncated_bytes > 0);
        CHECK(rep.orphaned == 3 - bad.segment);
        CHECK(files_with(work.path, ".mjl.orphan").size() == rep.orphaned);
        CHECK(files_with(work.path, ".mjl").size() == bad.segment + 1);
        CHECK(prefix_of(read_all(work.path), recs, static_cast<std::size_t>(k - 1)));
        auto w = Writer::open(opts(work.path));
        REQUIRE(w.has_value());
        CHECK(w->next_seq() == static_cast<Seq>(k));
    }
}

TEST_CASE("orphans: corrupting segment 2 of 4 renames segments 3 and 4 to .orphan and never deletes them") {
    TmpDir d("rec_orphan");
    const auto recs = write_many(opts(d.path), 242, [](int) { return std::size_t{1000}; });
    REQUIRE(recs.size() == 242);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() == 4);
    const Bytes s3 = read_file(segs[2].path), s4 = read_file(segs[3].path), i3 = read_file(index_path_for(segs[2].path));
    const Rec& bad = recs[63 + 10];  // 11th record of segment 2
    REQUIRE(bad.segment == 1);
    flip_payload_bit(segs[1].path, bad.offset, 0, 3);
    const RecoveryReport rep = recover(d.path);
    CHECK(rep.records == 63 + 10);
    CHECK(rep.orphaned == 2);
    CHECK(rep.segments == 2);
    CHECK(files_with(d.path, ".mjl").size() == 2);
    const auto orphans = files_with(d.path, ".mjl.orphan");
    REQUIRE(orphans.size() == 2);
    CHECK(read_file(segs[2].path + ".orphan") == s3);  // byte-identical, only renamed
    CHECK(read_file(segs[3].path + ".orphan") == s4);
    CHECK(read_file(index_path_for(segs[2].path) + ".orphan") == i3);
    CHECK_FALSE(fs::exists(segs[2].path));
    CHECK_FALSE(fs::exists(segs[3].path));
    // appending after recovery re-creates seq 74 in segment 2, and a later roll creates a fresh segment 3
    auto w = Writer::open(opts(d.path));
    REQUIRE(w.has_value());
    for (Seq s = 74; s < 74 + 70; ++s) CHECK(w->append(1, 1, 0, sp(payload_for_seq(s, 1000))) == s);
    CHECK(files_with(d.path, ".mjl").size() == 3);
    CHECK(files_with(d.path, ".mjl.orphan").size() == 2);
}

TEST_CASE("a second orphaning of the same segment names does not overwrite the first") {
    TmpDir d("rec_orphan2");
    REQUIRE(write_many(opts(d.path), 130, [](int) { return std::size_t{1000}; }).size() == 130);
    flip_payload_bit(list_segments(d.path)[0].path, 64, 0, 0);  // record 1 is bad: segments 2 and 3 go
    CHECK(recover(d.path).orphaned == 2);
    CHECK(files_with(d.path, ".mjl.orphan").size() == 2);
    {
        auto w = Writer::open(opts(d.path));
        REQUIRE(w.has_value());
        CHECK(w->next_seq() == 1);
        for (Seq s = 1; s <= 130; ++s) CHECK(w->append(1, 1, 0, sp(payload_for_seq(s, 1000))) == s);
    }
    REQUIRE(list_segments(d.path).size() == 3);  // the same three names exist again
    flip_payload_bit(list_segments(d.path)[0].path, 64, 0, 0);
    CHECK(recover(d.path).orphaned == 2);
    CHECK(files_with(d.path, ".mjl.orphan").size() == 2);
    CHECK(files_with(d.path, ".mjl.orphan.1").size() == 2);  // nothing was overwritten or deleted
}

TEST_CASE("bad segment headers and missing segments quarantine the segment and everything after it") {
    TmpDir d("rec_hdr");
    TmpDir work("rec_hdr_work");
    const auto recs = write_many(opts(d.path), 242, [](int) { return std::size_t{1000}; });
    REQUIRE(recs.size() == 242);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() == 4);
    {  // bad magic in segment 2
        copy_dir(d.path, work.path);
        const std::string p = work.path + "/" + segment_file_name(segs[1].first_seq);
        Bytes b = read_file(p);
        b[0] = std::byte{'X'};
        write_file(p, b);
        const RecoveryReport r = recover(work.path);
        CHECK(r.records == 63);
        CHECK(r.segments == 1);
        CHECK(r.orphaned == 3);
    }
    {  // segment 2 deleted: segment 3 no longer starts at last_seq + 1
        copy_dir(d.path, work.path);
        fs::remove(work.path + "/" + segment_file_name(segs[1].first_seq));
        const RecoveryReport r = recover(work.path);
        CHECK(r.records == 63);
        CHECK(r.orphaned == 2);
        auto w = Writer::open(opts(work.path));
        REQUIRE(w.has_value());
        CHECK(w->next_seq() == 64);
    }
    {  // header whose first_seq does not match its file name
        copy_dir(d.path, work.path);
        const std::string p = work.path + "/" + segment_file_name(segs[1].first_seq);
        Bytes b = read_file(p);
        const std::uint64_t wrong = segs[1].first_seq + 1;
        std::memcpy(b.data() + 16, &wrong, 8);
        write_file(p, b);
        const RecoveryReport r = recover(work.path);
        CHECK(r.records == 63);
        CHECK(r.orphaned == 3);
    }
    {  // an all-zero file (crash between ftruncate and the header store) is orphaned, not trusted
        copy_dir(d.path, work.path);
        const std::string p = work.path + "/" + segment_file_name(segs[3].first_seq);
        write_file(p, Bytes(1 << 16, std::byte{0}));
        const RecoveryReport r = recover(work.path);
        CHECK(r.records == 63 * 3);
        CHECK(r.orphaned == 1);
    }
}

TEST_CASE("an empty tail segment too small for the next record is replaced, not duplicated") {
    TmpDir d("rec_grow");
    { auto w = Writer::open(opts(d.path, 4096)); REQUIRE(w.has_value()); }
    auto w = Writer::open(opts(d.path, 16384));
    REQUIRE(w.has_value());
    CHECK(w->append(1, 1, 0, sp(payload_for_seq(1, 8000))) == 1);
    CHECK(w->segment_count() == 1);
    w.reset();
    CHECK(list_segments(d.path).size() == 1);
    CHECK(fs::file_size(list_segments(d.path)[0].path) == 16384);
    CHECK(read_all(d.path).size() == 1);
}

TEST_CASE("a damaged segment header field is caught by the header CRC") {
    TmpDir d("rec_hcrc");
    REQUIRE(write_many(opts(d.path, 4096), 3, [](int) { return std::size_t{40}; }).size() == 3);
    const std::string p = seg_path(d.path, 1);
    const Bytes good = read_file(p);
    for (const std::size_t at : {12u, 24u, 29u, 32u, 36u}) {  // seg_no, capacity (low, high), index_every, crc
        Bytes b = good;
        b[at] ^= std::byte{0x40};
        write_file(p, b);
        SegmentHeader h;
        CHECK_FALSE(decode_segment_header(b.data(), h));
        CHECK(verify(d.path).orphaned == 1);
        CHECK(read_all(d.path).empty());
        CHECK(fs::file_size(p) == 4096);  // a corrupted capacity never resizes the file
    }
}

TEST_CASE("first record of a later segment corrupt: that segment is kept empty and reused") {
    TmpDir d("rec_empty_seg");
    const auto recs = write_many(opts(d.path), 130, [](int) { return std::size_t{1000}; });
    REQUIRE(recs.size() == 130);
    const auto segs = list_segments(d.path);
    REQUIRE(segs.size() == 3);
    flip_payload_bit(segs[1].path, 64, 10, 5);
    const RecoveryReport r = recover(d.path);
    CHECK(r.records == 63);
    CHECK(r.segments == 2);
    CHECK(r.orphaned == 1);
    auto w = Writer::open(opts(d.path));
    REQUIRE(w.has_value());
    CHECK(w->next_seq() == 64);
    CHECK(w->append(1, 1, 0, sp(payload_for_seq(64, 10))) == 64);
    w.reset();
    CHECK(list_segments(d.path).size() == 2);
    const auto all = read_all(d.path);
    REQUIRE(all.size() == 64);
    CHECK(all.back().payload == payload_for_seq(64, 10));
}

TEST_CASE("seq gap and ver == 0 records with a valid CRC still end the journal; later valid records are not salvaged") {
    for (const int kind : {0, 1}) {
        TmpDir d("rec_gap");
        const auto recs = write_many(opts(d.path, 1 << 14), 8, [](int) { return std::size_t{40}; });
        REQUIRE(recs.size() == 8);
        const std::string p = seg_path(d.path, 1);
        detail::Mapping m;
        REQUIRE(m.open(p, true));
        std::byte* rec = m.mut() + recs[5].offset;  // record 6, valid CRC but wrong seq (kind 0) or ver 0 (kind 1)
        std::memset(rec, 0, 4);
        write_record_body(rec, 1, kind == 0 ? 1 : 0, kind == 0 ? 8 : 6, 6, sp(recs[5].payload));
        commit_record(rec, 40);
        m.reset();
        const RecoveryReport r = recover(d.path);
        CHECK(r.records == 5);
        CHECK(r.last_seq == 5);
        CHECK(r.truncated_bytes > 0);
        if (kind == 0) CHECK(r.had_crc_error);
        else CHECK(r.had_torn_tail);
        CHECK(read_all(d.path).size() == 5);  // records 7 and 8 were valid but are gone
        CHECK(Writer::open(opts(d.path, 1 << 14))->next_seq() == 6);
    }
}

TEST_CASE("P-4: any prefix truncation of a segment file recovers exactly the records fully inside it") {
    TmpDir d("rec_prefix");
    TmpDir work("rec_prefix_work");
    constexpr int kN = 40;
    const auto recs = write_many(opts(d.path), kN, [](int i) { return static_cast<std::size_t>(1 + (i * 53) % 300); });
    REQUIRE(recs.size() == kN);
    const std::string seg = seg_path(work.path, 1);
    std::vector<std::uint64_t> cuts{0, 1, 63, 64, 65, 96, 97, 65535};
    for (const Rec& r : recs) {
        const std::uint64_t end = r.offset + record_bytes(r.payload.size());
        cuts.insert(cuts.end(), {end - 1, end, end + 1});
    }
    auto rs = make_stream(3, 0, RngPurpose::TestData);
    for (int i = 0; i < 300; ++i) cuts.push_back(static_cast<std::uint64_t>(rs.uniform_int(0, 65536)));
    for (const std::uint64_t k : cuts) {
        copy_dir(d.path, work.path);
        fs::resize_file(seg, k);
        std::size_t want = 0;
        if (k >= kSegmentHeaderBytes)
            for (const Rec& r : recs)
                if (r.offset + record_bytes(r.payload.size()) <= k) ++want;
        const auto image = dir_image(work.path);
        const RecoveryReport dry = verify(work.path);
        CHECK(dir_image(work.path) == image);
        CHECK(dry.records == want);
        const RecoveryReport rep = recover(work.path);
        CHECK(same_report(dry, rep));
        REQUIRE(rep.records == want);
        CHECK(prefix_of(read_all(work.path), recs, want));
        if (k >= kSegmentHeaderBytes) {
            CHECK(fs::file_size(seg) == 65536);  // preallocated size restored
            CHECK(rep.segments == 1);
        } else {
            CHECK(rep.orphaned == 1);
        }
        auto w = Writer::open(opts(work.path));
        REQUIRE(w.has_value());
        CHECK(w->next_seq() == want + 1);
    }
}
