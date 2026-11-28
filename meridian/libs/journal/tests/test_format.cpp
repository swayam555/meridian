// On-disk format: record and segment layout, naming, probing every stop reason, write-protocol order.
#include <qc/test.hpp>

#include <cstring>

#include "jtest.hpp"
#include "meridian/journal/writer.hpp"

using namespace jt;

namespace {
template <class T>
T rd(const Bytes& b, std::size_t off) {
    T v;
    std::memcpy(&v, b.data() + off, sizeof v);
    return v;
}
// Builds one committed record by hand from the layout in the spec (independent of write_record_body).
Bytes hand_record(std::uint16_t type, std::uint16_t ver, std::uint64_t seq, std::int64_t ts, const Bytes& pl) {
    Bytes b(record_bytes(pl.size()), std::byte{0});
    std::memcpy(&b[8], &type, 2);
    std::memcpy(&b[10], &ver, 2);
    std::memcpy(&b[16], &seq, 8);
    std::memcpy(&b[24], &ts, 8);
    if (!pl.empty()) std::memcpy(&b[32], pl.data(), pl.size());
    const std::uint32_t crc = crc_ref(b.data() + 8, 24 + pl.size());
    std::memcpy(&b[4], &crc, 4);
    const std::uint32_t clen = static_cast<std::uint32_t>(pl.size()) + 1;
    std::memcpy(&b[0], &clen, 4);
    return b;
}
}  // namespace

TEST_CASE("sizes and padding") {
    CHECK(pad8(0) == 0);
    CHECK(pad8(1) == 8);
    CHECK(pad8(8) == 8);
    CHECK(pad8(9) == 16);
    CHECK(record_bytes(0) == 32);   // exact: header only
    CHECK(record_bytes(1) == 40);
    CHECK(record_bytes(64) == 96);
    CHECK(kSegmentHeaderBytes == 64);
}

TEST_CASE("file naming is seg-<first_seq:016x>.mjl and round trips") {
    CHECK(segment_file_name(1) == "seg-0000000000000001.mjl");
    CHECK(segment_file_name(0xDEADBEEFull) == "seg-00000000deadbeef.mjl");
    CHECK(index_file_name(255) == "seg-00000000000000ff.idx");
    Seq s = 0;
    CHECK(parse_segment_file_name("seg-00000000deadbeef.mjl", s));
    CHECK(s == 0xDEADBEEFull);
    CHECK_FALSE(parse_segment_file_name("seg-00000000DEADBEEF.mjl", s));  // lower-case hex only
    CHECK_FALSE(parse_segment_file_name("seg-0000000000000001.mjl.orphan", s));
    CHECK_FALSE(parse_segment_file_name("seg-0000000000000001.idx", s));
    CHECK_FALSE(parse_segment_file_name("seg-1.mjl", s));
    CHECK(index_path_for("d/seg-0000000000000001.mjl") == "d/seg-0000000000000001.idx");
}

TEST_CASE("segment header layout") {
    SegmentHeader h;
    h.seg_no = 7;
    h.first_seq = 0x0102030405060708ull;
    h.capacity = 65536;
    h.index_every = 100;
    Bytes b(64, std::byte{0xAB});
    encode_segment_header(b.data(), h);
    CHECK(std::memcmp(b.data(), "MERJNL01", 8) == 0);
    CHECK(rd<std::uint32_t>(b, 8) == 1);
    CHECK(rd<std::uint32_t>(b, 12) == 7);
    CHECK(rd<std::uint64_t>(b, 16) == 0x0102030405060708ull);
    CHECK(rd<std::uint64_t>(b, 24) == 65536);
    CHECK(rd<std::uint32_t>(b, 32) == 100);
    CHECK(rd<std::uint32_t>(b, 36) == crc_ref(b.data() + 8, 28));
    for (std::size_t i = 40; i < 64; ++i) CHECK(b[i] == std::byte{0});  // the rest of the header is zero
    SegmentHeader d;
    REQUIRE(decode_segment_header(b.data(), d));
    CHECK(d.seg_no == 7);
    CHECK(d.first_seq == h.first_seq);
    CHECK(d.capacity == 65536);
    CHECK(d.index_every == 100);
    b[0] = std::byte{'X'};
    CHECK_FALSE(decode_segment_header(b.data(), d));  // bad magic
    b[0] = std::byte{'M'};
    b[8] = std::byte{2};
    CHECK_FALSE(decode_segment_header(b.data(), d));  // bad version
}

TEST_CASE("record layout equals the hand-built bytes, for payload sizes 0..40") {
    for (std::size_t n = 0; n <= 40; ++n) {
        const Bytes pl = payload_for_seq(n + 1, n);
        const Bytes want = hand_record(0xBEEF, 3, 1000 + n, -123456789012345ll, pl);
        Bytes got(want.size(), std::byte{0xCC});  // dirty memory: padding must be zeroed by the writer
        write_record_body(got.data(), 0xBEEF, 3, 1000 + n, -123456789012345ll, sp(pl));
        commit_record(got.data(), static_cast<std::uint32_t>(n));
        CHECK(got == want);  // exact: layout, crc and padding
        CHECK(rd<std::uint32_t>(got, 0) == n + 1);
        const RecordProbe p = probe_record(got.data(), got.size(), 0, 1000 + n);
        CHECK(p.status == RecordStatus::Ok);
        CHECK(p.payload_len == n);
    }
}

TEST_CASE("write protocol order: the body (with crc) is complete before the commit store") {
    const Bytes pl = payload_for_seq(5, 100);
    Bytes seg(4096, std::byte{0});
    write_record_body(seg.data() + 64, 9, 1, 1, 42, sp(pl));
    // After step 1 the record is invisible (clen == 0) although every other field and the crc are final.
    CHECK(probe_record(seg.data(), seg.size(), 64, 1).status == RecordStatus::Empty);
    CHECK(rd<std::uint32_t>(seg, 64) == 0);
    CHECK(rd<std::uint32_t>(seg, 64 + 4) == crc_ref(seg.data() + 64 + 8, 24 + 100));
    CHECK(rd<std::uint64_t>(seg, 64 + 16) == 1);
    CHECK(std::memcmp(seg.data() + 64 + 32, pl.data(), 100) == 0);
    commit_record(seg.data() + 64, 100);
    const RecordProbe p = probe_record(seg.data(), seg.size(), 64, 1);
    CHECK(p.status == RecordStatus::Ok);
    CHECK(p.payload_len == 100);
}

TEST_CASE("probe_record reports every stop reason of the recovery rules") {
    const Bytes pl = payload_for_seq(1, 20);
    const Bytes rec = hand_record(1, 1, 5, 0, pl);
    const auto place = [&](Bytes r) {
        Bytes seg(1024, std::byte{0});
        std::memcpy(seg.data() + 64, r.data(), r.size());
        return seg;
    };
    CHECK(probe_record(place(rec).data(), 1024, 64, 5).status == RecordStatus::Ok);
    CHECK(probe_record(place(rec).data(), 1024, 64, 4).status == RecordStatus::BadSeq);
    CHECK(probe_record(place(rec).data(), 1024, 64, 6).status == RecordStatus::BadSeq);
    CHECK(probe_record(place(rec).data(), 1024, 200, 5).status == RecordStatus::Empty);  // zeros: len == 0
    CHECK(probe_record(place(rec).data(), 1024, 1024 - 8, 5).status == RecordStatus::Empty);  // < 32 bytes remain
    CHECK(probe_record(place(rec).data(), 64 + 32 + 20, 64, 5).status == RecordStatus::Overrun);  // padding no longer fits
    CHECK(probe_record(place(rec).data(), 64 + 32 + 24, 64, 5).status == RecordStatus::Ok);       // exactly fits
    {
        Bytes s = place(rec);
        s[64 + 32 + 3] ^= std::byte{0x10};  // flip a payload bit
        CHECK(probe_record(s.data(), 1024, 64, 5).status == RecordStatus::BadCrc);
        CHECK(probe_record(s.data(), 1024, 64, 5, false).status == RecordStatus::Ok);  // crc check skipped on request
    }
    {
        Bytes s = place(rec);
        s[64 + 4] ^= std::byte{1};  // flip a bit of the stored crc
        CHECK(probe_record(s.data(), 1024, 64, 5).status == RecordStatus::BadCrc);
    }
    {
        Bytes s = place(hand_record(1, 0, 5, 0, pl));  // valid crc, ver == 0
        CHECK(probe_record(s.data(), 1024, 64, 5).status == RecordStatus::BadVersion);
    }
    {
        Bytes s = place(rec);
        const std::uint32_t huge = 0xFFFFFFF0u;
        std::memcpy(s.data() + 64, &huge, 4);  // length far beyond the segment
        CHECK(probe_record(s.data(), 1024, 64, 5).status == RecordStatus::Overrun);
    }
    {
        const Bytes e = hand_record(1, 1, 5, 0, {});  // zero-length payload is a legal committed record
        const Bytes s = place(e);
        const RecordProbe p = probe_record(s.data(), 1024, 64, 5);
        CHECK(p.status == RecordStatus::Ok);
        CHECK(p.payload_len == 0);
    }
}

TEST_CASE("index file round trip and partial trailing entry") {
    TmpDir d("format_idx");
    const std::string p = d.path + "/x.idx";
    CHECK(read_index(p).empty());
    const std::vector<IndexEntry> e{{1, 64}, {1025, 90000}, {2049, 7}};
    REQUIRE(write_index(p, e));
    CHECK(read_index(p) == e);
    Bytes raw = read_file(p);
    raw.resize(raw.size() - 5);  // cut into the last entry
    write_file(p, raw);
    CHECK(read_index(p) == std::vector<IndexEntry>(e.begin(), e.begin() + 2));
}

TEST_CASE("a Writer produces exactly the specified bytes on disk") {
    TmpDir d("format_disk");
    Options o;
    o.dir = d.path;
    o.segment_bytes = 4096;
    o.index_every = 2;
    {
        auto w = Writer::open(o);
        REQUIRE(w.has_value());
        const Bytes a = payload_for_seq(1, 5), c = payload_for_seq(3, 0);
        CHECK(w->append(7, 2, 111, sp(a)) == 1);
        CHECK(w->append(8, 1, 222, {}) == 2);
        CHECK(w->append(9, 1, 333, sp(c)) == 3);
    }
    const Bytes f = read_file(d.path + "/" + segment_file_name(1));
    REQUIRE(f.size() == 4096);
    CHECK(std::memcmp(f.data(), "MERJNL01", 8) == 0);
    CHECK(rd<std::uint64_t>(f, 24) == 4096);
    CHECK(f == [&] {  // whole image equals header + hand-built records + zeros
        Bytes want(4096, std::byte{0});
        SegmentHeader h;
        h.first_seq = 1;
        h.capacity = 4096;
        h.index_every = 2;
        encode_segment_header(want.data(), h);
        std::size_t off = 64;
        const std::vector<Bytes> recs{hand_record(7, 2, 1, 111, payload_for_seq(1, 5)), hand_record(8, 1, 2, 222, {}),
                                      hand_record(9, 1, 3, 333, {})};
        for (const auto& r : recs) {
            std::memcpy(want.data() + off, r.data(), r.size());
            off += r.size();
        }
        return want;
    }());
    // index_every = 2: entries for seq 1 and 3
    CHECK(read_index(d.path + "/" + index_file_name(1)) == std::vector<IndexEntry>{{1, 64}, {3, 64 + 40 + 32}});
}
