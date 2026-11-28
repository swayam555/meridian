#include "meridian/journal/recovery.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "meridian/journal/format.hpp"

namespace meridian::journal {
namespace {
namespace fs = std::filesystem;

struct SegScan {
    std::uint64_t records = 0, end_off = kSegmentHeaderBytes;
    Seq last = 0;
    RecordStatus stop = RecordStatus::Empty;
    std::vector<IndexEntry> idx;
};

SegScan scan_segment(const std::byte* base, const SegmentHeader& h, std::uint64_t cap) {
    SegScan s;
    s.last = h.first_seq - 1;
    for (;;) {
        const RecordProbe p = probe_record(base, cap, s.end_off, s.last + 1);
        if (p.status != RecordStatus::Ok) {
            s.stop = p.status;
            return s;
        }
        if ((s.last + 1 - h.first_seq) % h.index_every == 0) s.idx.push_back({s.last + 1, s.end_off});
        ++s.records;
        ++s.last;
        s.end_off += record_bytes(p.payload_len);
    }
}

// Offset just past the last non-zero byte in [from, size), or 0 if the range is all zero. 'from' is 8-aligned.
std::uint64_t last_nonzero_end(const std::byte* base, std::uint64_t from, std::uint64_t size) {
    std::uint64_t last = 0, o = from;
    for (; o + 8 <= size; o += 8) {
        std::uint64_t w;
        std::memcpy(&w, base + o, 8);
        if (w != 0) {
            const int hi = 7 - (__builtin_clzll(w) >> 3);  // highest non-zero byte of the little-endian word
            last = o + static_cast<std::uint64_t>(hi) + 1;
        }
    }
    for (; o < size; ++o)
        if (base[o] != std::byte{0}) last = o + 1;
    return last;
}

void orphan_file(const std::string& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return;
    std::string to = path + ".orphan";
    for (int i = 1; fs::exists(to, ec); ++i) to = path + ".orphan." + std::to_string(i);
    fs::rename(path, to, ec);
}

bool is_dir(const std::string& d) {
    std::error_code ec;
    return fs::is_directory(d, ec);
}
}  // namespace

namespace detail {
RecoveryReport recover_dir(const std::string& dir, bool repair, TailInfo* tail) {
    RecoveryReport rep;
    if (tail != nullptr) *tail = TailInfo{};
    if (!is_dir(dir)) return rep;
    const std::vector<SegmentFile> segs = list_segments(dir);
    bool damaged = false;  // a bad record was found: every later segment is invalid
    Seq expect_first = 0;  // first_seq the next segment must carry (0 = no constraint, for the first segment)
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const SegmentFile& sf = segs[i];
        const auto quarantine = [&] {
            ++rep.orphaned;
            if (repair) {
                orphan_file(sf.path);
                orphan_file(index_path_for(sf.path));
            }
        };
        if (damaged) {
            quarantine();
            continue;
        }
        detail::Mapping m;
        SegmentHeader h;
        const bool ok = m.open(sf.path, repair) && m.size() >= kSegmentHeaderBytes && decode_segment_header(m.data(), h) &&
                        h.first_seq == sf.first_seq && (i == 0 || h.first_seq == expect_first);
        if (!ok) {
            damaged = true;
            quarantine();
            continue;
        }
        const std::uint64_t size = std::min<std::uint64_t>(h.capacity, m.size());
        const SegScan sc = scan_segment(m.data(), h, size);
        const std::uint64_t nz = last_nonzero_end(m.data(), sc.end_off, size);
        const std::uint64_t garbage = nz > sc.end_off ? nz - sc.end_off : 0;
        if (garbage != 0) {
            rep.truncated_bytes += garbage;
            if (repair) std::memset(m.mut() + sc.end_off, 0, nz - sc.end_off);
        }
        if (sc.stop == RecordStatus::BadCrc || sc.stop == RecordStatus::BadSeq) rep.had_crc_error = true;
        else if (sc.stop == RecordStatus::Overrun || sc.stop == RecordStatus::BadVersion || garbage != 0) rep.had_torn_tail = true;
        if (sc.stop != RecordStatus::Empty || garbage != 0) damaged = true;
        const bool short_file = m.size() < h.capacity;  // interrupted copy: restore the preallocated size
        m.reset();
        if (repair && short_file && ::truncate(sf.path.c_str(), static_cast<off_t>(h.capacity)) != 0)
            throw std::runtime_error("journal::recover: cannot restore segment size of " + sf.path);

        const std::string ip = index_path_for(sf.path);
        const bool idx_present = fs::exists(ip);
        if (!idx_present || read_index(ip) != sc.idx) {
            if (idx_present || !sc.idx.empty()) rep.index_rebuilt = true;  // a missing index of an empty segment is normal
            if (repair) write_index(ip, sc.idx);
        }
        ++rep.segments;
        rep.records += sc.records;
        if (sc.records != 0) rep.last_seq = sc.last;
        expect_first = sc.last + 1;
        if (tail != nullptr) {
            tail->present = true;
            tail->path = sf.path;
            tail->first_seq = h.first_seq;
            tail->capacity = h.capacity;
            tail->end_offset = sc.end_off;
            tail->next_seq = sc.last + 1;
            tail->index_every = h.index_every;
            tail->index_entries = sc.idx.size();
        }
    }
    return rep;
}
}  // namespace detail

RecoveryReport recover(const std::string& dir) {
    if (!is_dir(dir)) return {};
    const auto lock = detail::DirLock::try_lock(dir);
    if (!lock) throw std::runtime_error("journal::recover: directory is locked by a writer: " + dir);
    return detail::recover_dir(dir, true, nullptr);
}

RecoveryReport verify(const std::string& dir) { return detail::recover_dir(dir, false, nullptr); }

}  // namespace meridian::journal
