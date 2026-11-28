#include "meridian/journal/format.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "meridian/core/crc32c.hpp"

namespace meridian::journal {
namespace {
constexpr char kMagic[8] = {'M', 'E', 'R', 'J', 'N', 'L', '0', '1'};

template <class T>
void put(std::byte* p, T v) noexcept { std::memcpy(p, &v, sizeof v); }
template <class T>
T get(const std::byte* p) noexcept {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
std::uint64_t magic_word() noexcept { return get<std::uint64_t>(reinterpret_cast<const std::byte*>(kMagic)); }
}  // namespace

void encode_segment_header(std::byte* dst, const SegmentHeader& h) noexcept {
    std::memset(dst, 0, kSegmentHeaderBytes);
    put(dst + 8, h.version);
    put(dst + 12, h.seg_no);
    put(dst + 16, h.first_seq);
    put(dst + 24, h.capacity);
    put(dst + 32, h.index_every);
    put(dst + 36, core::crc32c(std::span<const std::byte>(dst + 8, 28)));
    std::atomic_ref<std::uint64_t>(*reinterpret_cast<std::uint64_t*>(dst)).store(magic_word(), std::memory_order_release);
}

bool decode_segment_header(const std::byte* src, SegmentHeader& out) noexcept {
    const std::uint64_t m = __atomic_load_n(reinterpret_cast<const std::uint64_t*>(src), __ATOMIC_ACQUIRE);
    if (m != magic_word()) return false;
    if (get<std::uint32_t>(src + 36) != core::crc32c(std::span<const std::byte>(src + 8, 28))) return false;
    out.version = get<std::uint32_t>(src + 8);
    if (out.version != kFormatVersion) return false;
    out.seg_no = get<std::uint32_t>(src + 12);
    out.first_seq = get<std::uint64_t>(src + 16);
    out.capacity = get<std::uint64_t>(src + 24);
    out.index_every = get<std::uint32_t>(src + 32);
    return out.first_seq != 0 && out.index_every != 0 && out.capacity >= kMinSegmentBytes && out.capacity % 8 == 0;
}

std::uint32_t record_crc(const std::byte* rec, std::uint32_t payload_len) noexcept {
    return core::crc32c(std::span<const std::byte>(rec + 8, 24u + payload_len));
}

RecordProbe probe_record(const std::byte* seg, std::uint64_t cap, std::uint64_t off, Seq expect_seq,
                         bool verify_crc) noexcept {
    if (off > cap || cap - off < kRecordHeaderBytes) return {RecordStatus::Empty, 0};
    const std::byte* p = seg + off;
    const std::uint32_t clen = __atomic_load_n(reinterpret_cast<const std::uint32_t*>(p), __ATOMIC_ACQUIRE);
    if (clen == 0) return {RecordStatus::Empty, 0};
    const std::uint32_t plen = clen - 1;
    if (record_bytes(plen) > cap - off) return {RecordStatus::Overrun, plen};
    if (verify_crc && get<std::uint32_t>(p + 4) != record_crc(p, plen)) return {RecordStatus::BadCrc, plen};
    if (get<std::uint64_t>(p + 16) != expect_seq) return {RecordStatus::BadSeq, plen};
    if (get<std::uint16_t>(p + 10) == 0) return {RecordStatus::BadVersion, plen};
    return {RecordStatus::Ok, plen};
}

void write_record_body(std::byte* rec, std::uint16_t type, std::uint16_t ver, Seq seq, Ts ts,
                       std::span<const std::byte> payload) noexcept {
    const auto plen = static_cast<std::uint32_t>(payload.size());
    put(rec + 8, type);
    put(rec + 10, ver);
    put<std::uint32_t>(rec + 12, 0);
    put(rec + 16, seq);
    put(rec + 24, ts);
    if (plen != 0) std::memcpy(rec + kRecordHeaderBytes, payload.data(), plen);
    const std::uint64_t pad = pad8(plen) - plen;
    if (pad != 0) std::memset(rec + kRecordHeaderBytes + plen, 0, pad);
    put(rec + 4, record_crc(rec, plen));
}

void commit_record(std::byte* rec, std::uint32_t payload_len) noexcept {
    std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(rec)).store(payload_len + 1u, std::memory_order_release);
}

std::string segment_file_name(Seq first_seq) {
    char b[40];
    std::snprintf(b, sizeof b, "seg-%016" PRIx64 ".mjl", first_seq);
    return b;
}
std::string index_file_name(Seq first_seq) {
    char b[40];
    std::snprintf(b, sizeof b, "seg-%016" PRIx64 ".idx", first_seq);
    return b;
}
bool parse_segment_file_name(std::string_view name, Seq& first_seq) {
    if (name.size() != 4 + 16 + 4 || name.substr(0, 4) != "seg-" || name.substr(20) != ".mjl") return false;
    Seq v = 0;
    for (const char c : name.substr(4, 16)) {
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
        else return false;
        v = (v << 4) | static_cast<Seq>(d);
    }
    first_seq = v;
    return true;
}
std::string index_path_for(const std::string& segment_path) {
    return segment_path.substr(0, segment_path.size() - 4) + ".idx";
}

std::vector<SegmentFile> list_segments(const std::string& dir) {
    namespace fs = std::filesystem;
    std::vector<SegmentFile> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        Seq s = 0;
        if (parse_segment_file_name(it->path().filename().string(), s)) out.push_back({s, it->path().string()});
    }
    std::sort(out.begin(), out.end(), [](const SegmentFile& a, const SegmentFile& b) { return a.first_seq < b.first_seq; });
    return out;
}

std::vector<IndexEntry> read_index(const std::string& path) {
    std::vector<IndexEntry> v;
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return v;
    struct stat st {};
    if (::fstat(fd, &st) == 0 && st.st_size > 0) {
        v.resize(static_cast<std::size_t>(st.st_size) / sizeof(IndexEntry));
        const std::size_t want = v.size() * sizeof(IndexEntry);
        std::size_t got = 0;
        while (got < want) {
            const ssize_t r = ::pread(fd, reinterpret_cast<char*>(v.data()) + got, want - got, static_cast<off_t>(got));
            if (r <= 0) break;
            got += static_cast<std::size_t>(r);
        }
        v.resize(got / sizeof(IndexEntry));
    }
    ::close(fd);
    return v;
}

bool write_index(const std::string& path, std::span<const IndexEntry> entries) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    const char* p = reinterpret_cast<const char*>(entries.data());
    const std::size_t want = entries.size_bytes();
    std::size_t put_n = 0;
    while (put_n < want) {
        const ssize_t r = ::write(fd, p + put_n, want - put_n);
        if (r <= 0) break;
        put_n += static_cast<std::size_t>(r);
    }
    ::close(fd);
    return put_n == want;
}

namespace detail {
Mapping& Mapping::operator=(Mapping&& o) noexcept {
    if (this != &o) {
        reset();
        p_ = o.p_;
        n_ = o.n_;
        o.p_ = nullptr;
        o.n_ = 0;
    }
    return *this;
}
bool Mapping::open(const std::string& path, bool writable) {
    reset();
    const int fd = ::open(path.c_str(), writable ? O_RDWR : O_RDONLY);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    void* m = ::mmap(nullptr, static_cast<std::size_t>(st.st_size), writable ? PROT_READ | PROT_WRITE : PROT_READ,
                     MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return false;
    p_ = static_cast<std::byte*>(m);
    n_ = static_cast<std::size_t>(st.st_size);
    return true;
}
void Mapping::reset() noexcept {
    if (p_ != nullptr) ::munmap(p_, n_);
    p_ = nullptr;
    n_ = 0;
}
void Mapping::sync_async(std::size_t len) const noexcept {
    if (p_ != nullptr) ::msync(p_, std::min(len, n_), MS_ASYNC);
}

std::optional<DirLock> DirLock::try_lock(const std::string& dir) {
    const int fd = ::open((dir + "/LOCK").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return std::nullopt;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return std::nullopt;
    }
    return DirLock(fd);
}
DirLock& DirLock::operator=(DirLock&& o) noexcept {
    if (this != &o) {
        if (fd_ >= 0) ::close(fd_);
        fd_ = o.fd_;
        o.fd_ = -1;
    }
    return *this;
}
DirLock::~DirLock() {
    if (fd_ >= 0) ::close(fd_);
}
}  // namespace detail
}  // namespace meridian::journal
