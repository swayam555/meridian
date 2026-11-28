#include "meridian/journal/writer.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>

#include "meridian/journal/format.hpp"

namespace meridian::journal {

struct Writer::Impl {
    Options opt;
    std::uint64_t new_cap = 0;  // capacity of segments created by this Writer
    std::optional<detail::DirLock> lock;
    detail::Mapping map;
    std::uint64_t cap = 0;  // capacity of the current segment
    std::uint64_t wpos = kSegmentHeaderBytes;
    Seq next = 1, seg_first = 1, next_idx_seq = 1;
    std::uint32_t seg_no = 0, index_every = kDefaultIndexEvery;
    std::uint64_t idx_count = 0, nsegs = 0;
    int idx_fd = -1;
    bool idx_ok = true;

    ~Impl() { close_idx(); }
    void close_idx() noexcept {
        if (idx_fd >= 0) ::close(idx_fd);
        idx_fd = -1;
    }
    std::string path_of(Seq first) const { return opt.dir + "/" + segment_file_name(first); }

    void open_idx(const std::string& seg_path, bool truncate) {
        close_idx();
        idx_fd = ::open(index_path_for(seg_path).c_str(), O_RDWR | O_CREAT | (truncate ? O_TRUNC : 0) | O_CLOEXEC, 0644);
        idx_ok = idx_fd >= 0;
    }

    void create_segment(Seq first) {
        const std::string path = path_of(first);
        const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0) throw std::runtime_error("journal: cannot create segment " + path);
        if (::ftruncate(fd, static_cast<off_t>(new_cap)) != 0) {
            ::close(fd);
            ::unlink(path.c_str());
            throw std::runtime_error("journal: ftruncate failed for " + path);
        }
        ::close(fd);
        if (!map.open(path, true)) {
            ::unlink(path.c_str());
            throw std::runtime_error("journal: mmap failed for " + path);
        }
        index_every = opt.index_every == 0 ? kDefaultIndexEvery : opt.index_every;
        SegmentHeader h;
        h.seg_no = seg_no;
        h.first_seq = first;
        h.capacity = new_cap;
        h.index_every = index_every;
        encode_segment_header(map.mut(), h);
        cap = new_cap;
        wpos = kSegmentHeaderBytes;
        seg_first = first;
        next_idx_seq = first;
        idx_count = 0;
        ++nsegs;
        open_idx(path, true);
    }

    void roll() {
        if (opt.msync_on_roll) map.sync_async(wpos);
        map.reset();
        cap = 0;  // if creating the next segment throws, no later append may use the unmapped one
        if (next == seg_first) {  // empty tail too small for this record (re-opened with a larger segment_bytes)
            std::error_code ec;
            std::filesystem::remove(path_of(seg_first), ec);
            --nsegs;
        } else {
            ++seg_no;
        }
        create_segment(next);
    }
};

Writer::Writer(std::unique_ptr<Impl> p) noexcept : impl_(std::move(p)) {}
Writer::Writer(Writer&&) noexcept = default;
Writer& Writer::operator=(Writer&&) noexcept = default;
Writer::~Writer() = default;

std::optional<Writer> Writer::open(const Options& o, RecoveryReport* rep) {
    if (o.segment_bytes < kMinSegmentBytes) throw std::invalid_argument("journal: segment_bytes too small");
    std::error_code ec;
    std::filesystem::create_directories(o.dir, ec);
    auto impl = std::make_unique<Impl>();
    impl->opt = o;
    impl->new_cap = o.segment_bytes & ~std::uint64_t{7};
    impl->lock = detail::DirLock::try_lock(o.dir);
    if (!impl->lock) return std::nullopt;

    detail::TailInfo tail;
    const RecoveryReport r = detail::recover_dir(o.dir, true, &tail);
    if (rep != nullptr) *rep = r;
    if (!tail.present) {
        impl->next = 1;
        impl->create_segment(1);
    } else {
        if (!impl->map.open(tail.path, true)) throw std::runtime_error("journal: cannot map " + tail.path);
        impl->cap = std::min<std::uint64_t>(tail.capacity, impl->map.size());
        impl->wpos = tail.end_offset;
        impl->next = tail.next_seq;
        impl->seg_first = tail.first_seq;
        impl->index_every = tail.index_every;
        impl->idx_count = tail.index_entries;
        impl->next_idx_seq = tail.first_seq + tail.index_entries * tail.index_every;
        impl->nsegs = r.segments;
        SegmentHeader h;
        decode_segment_header(impl->map.data(), h);
        impl->seg_no = h.seg_no;
        impl->open_idx(tail.path, false);
    }
    Writer w(std::move(impl));
    return std::optional<Writer>(std::move(w));
}

Seq Writer::append(std::uint16_t type, std::uint16_t ver, Ts ts, std::span<const std::byte> payload) {
    Impl& s = *impl_;
    if (ver == 0) throw std::invalid_argument("journal: ver must be non-zero");
    if (payload.size() >= 0xFFFFFFFFull) return 0;
    const auto plen = static_cast<std::uint32_t>(payload.size());
    const std::uint64_t need = record_bytes(plen);
    if (need > s.new_cap - kSegmentHeaderBytes) return 0;
    if (s.wpos + need > s.cap) s.roll();
    std::byte* rec = s.map.mut() + s.wpos;
    const Seq seq = s.next;
    write_record_body(rec, type, ver, seq, ts, payload);
    commit_record(rec, plen);
    if (seq == s.next_idx_seq) {
        if (s.idx_ok) {
            const IndexEntry e{seq, s.wpos};
            if (::pwrite(s.idx_fd, &e, sizeof e, static_cast<off_t>(s.idx_count * sizeof e)) != static_cast<ssize_t>(sizeof e))
                s.idx_ok = false;  // the index is rebuildable: stop maintaining it, recovery will regenerate it
        }
        ++s.idx_count;
        s.next_idx_seq += s.index_every;
    }
    s.wpos += need;
    ++s.next;
    return seq;
}

void Writer::flush() { impl_->map.sync_async(impl_->wpos); }
Seq Writer::next_seq() const noexcept { return impl_->next; }
std::uint64_t Writer::segment_count() const noexcept { return impl_->nsegs; }

}  // namespace meridian::journal
