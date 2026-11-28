#include "meridian/journal/reader.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>

#include "meridian/journal/format.hpp"

namespace meridian::journal {

struct Reader::Impl {
    std::string dir;
    std::vector<SegmentFile> segs;
    std::size_t cur = static_cast<std::size_t>(-1);  // index into segs of the mapped segment
    detail::Mapping map;
    SegmentHeader hdr;
    std::uint64_t cap = 0, off = kSegmentHeaderBytes;
    Seq expect = 0;  // seq the record at `off` must carry

    void refresh() {
        const Seq cur_first = cur < segs.size() ? segs[cur].first_seq : 0;
        segs = list_segments(dir);
        if (cur_first != 0) {
            cur = static_cast<std::size_t>(-1);
            for (std::size_t i = 0; i < segs.size(); ++i)
                if (segs[i].first_seq == cur_first) cur = i;
        }
    }
    // Maps segment i and puts the cursor at its first record. False if it is not (yet) a valid segment.
    bool map_segment(std::size_t i) {
        detail::Mapping m;
        SegmentHeader h;
        if (!m.open(segs[i].path, false) || m.size() < kSegmentHeaderBytes || !decode_segment_header(m.data(), h) ||
            h.first_seq != segs[i].first_seq)
            return false;
        map = std::move(m);
        hdr = h;
        cap = std::min<std::uint64_t>(h.capacity, map.size());
        off = kSegmentHeaderBytes;
        expect = h.first_seq;
        cur = i;
        return true;
    }
    bool ensure_mapped() {
        if (cur < segs.size() && map) return true;
        if (segs.empty()) refresh();
        return !segs.empty() && map_segment(0);
    }
    bool emit(std::uint32_t plen, RecordView& out) {
        const std::byte* p = map.data() + off;
        std::uint16_t t, v;
        std::uint64_t sq;
        std::int64_t ts;
        std::memcpy(&t, p + 8, 2);
        std::memcpy(&v, p + 10, 2);
        std::memcpy(&sq, p + 16, 8);
        std::memcpy(&ts, p + 24, 8);
        out = RecordView{t, v, sq, ts, std::span<const std::byte>(p + kRecordHeaderBytes, plen)};
        off += record_bytes(plen);
        ++expect;
        return true;
    }
    bool next(RecordView& out) {
        if (!ensure_mapped()) return false;
        RecordProbe pr = probe_record(map.data(), cap, off, expect);
        if (pr.status == RecordStatus::Ok) return emit(pr.payload_len, out);
        if (pr.status != RecordStatus::Empty) return false;
        // End of this segment's committed data. If the writer has rolled, a segment starting at `expect` exists.
        // Re-list if the cached successor is missing or wrong: a listing taken while the writer was creating files can
        // see a later segment but not an earlier one.
        if (cur + 1 >= segs.size() || segs[cur + 1].first_seq != expect) refresh();
        if (cur + 1 >= segs.size() || segs[cur + 1].first_seq != expect) return false;
        pr = probe_record(map.data(), cap, off, expect);  // closes the race with a commit just before the roll
        if (pr.status == RecordStatus::Ok) return emit(pr.payload_len, out);
        if (pr.status != RecordStatus::Empty) return false;
        if (!map_segment(cur + 1)) return false;
        pr = probe_record(map.data(), cap, off, expect);
        return pr.status == RecordStatus::Ok && emit(pr.payload_len, out);
    }
    // Last committed seq of a segment, scanning without CRC checks and starting from the last valid index entry.
    static Seq scan_last(const SegmentFile& sf) {
        detail::Mapping m;
        SegmentHeader h;
        if (!m.open(sf.path, false) || m.size() < kSegmentHeaderBytes || !decode_segment_header(m.data(), h)) return sf.first_seq - 1;
        const std::uint64_t cap = std::min<std::uint64_t>(h.capacity, m.size());
        std::uint64_t off = kSegmentHeaderBytes;
        Seq last = sf.first_seq - 1;
        const auto idx = read_index(index_path_for(sf.path));
        for (auto it = idx.rbegin(); it != idx.rend(); ++it) {
            if (it->offset < kSegmentHeaderBytes || it->offset % 8 != 0 || it->seq < sf.first_seq) continue;
            if (probe_record(m.data(), cap, it->offset, it->seq, false).status == RecordStatus::Ok) {
                off = it->offset;
                last = it->seq - 1;
            }
            break;
        }
        for (;;) {
            const RecordProbe p = probe_record(m.data(), cap, off, last + 1, false);
            if (p.status != RecordStatus::Ok) return last;
            ++last;
            off += record_bytes(p.payload_len);
        }
    }
};

Reader::Reader(std::unique_ptr<Impl> p) noexcept : impl_(std::move(p)) {}
Reader::Reader(Reader&&) noexcept = default;
Reader& Reader::operator=(Reader&&) noexcept = default;
Reader::~Reader() = default;

std::optional<Reader> Reader::open(const std::string& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return std::nullopt;
    auto impl = std::make_unique<Impl>();
    impl->dir = dir;
    impl->segs = list_segments(dir);
    Reader r(std::move(impl));
    return std::optional<Reader>(std::move(r));
}

bool Reader::next(RecordView& out) { return impl_->next(out); }

void Reader::rewind() {
    Impl& s = *impl_;
    s.map.reset();
    s.cur = static_cast<std::size_t>(-1);
    s.refresh();
}

bool Reader::seek(Seq seq) {
    Impl& s = *impl_;
    s.refresh();
    if (s.segs.empty() || seq < s.segs.front().first_seq) return false;
    std::size_t i = 0;
    while (i + 1 < s.segs.size() && s.segs[i + 1].first_seq <= seq) ++i;
    if (!s.map_segment(i)) return false;
    // Start from the nearest index entry that really points at its record, else from the segment start.
    const auto idx = read_index(index_path_for(s.segs[i].path));
    auto it = std::upper_bound(idx.begin(), idx.end(), seq, [](Seq v, const IndexEntry& e) { return v < e.seq; });
    while (it != idx.begin()) {
        --it;
        if (it->offset < kSegmentHeaderBytes || it->offset % 8 != 0 || it->seq < s.hdr.first_seq) continue;
        if (probe_record(s.map.data(), s.cap, it->offset, it->seq, false).status == RecordStatus::Ok) {
            s.off = it->offset;
            s.expect = it->seq;
        }
        break;
    }
    for (;;) {
        const bool target = s.expect == seq;
        const RecordProbe p = probe_record(s.map.data(), s.cap, s.off, s.expect, target);
        if (p.status != RecordStatus::Ok) return false;
        if (target) return true;
        s.off += record_bytes(p.payload_len);
        ++s.expect;
    }
}

Seq Reader::first_seq() const {
    impl_->refresh();
    return impl_->segs.empty() ? 0 : impl_->segs.front().first_seq;
}

Seq Reader::last_seq() const {
    impl_->refresh();
    return impl_->segs.empty() ? 0 : Impl::scan_last(impl_->segs.back());
}

}  // namespace meridian::journal
