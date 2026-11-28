// On-disk format of the journal (ARCHITECTURE 6.2) plus the small shared helpers every journal component uses:
// record/segment codecs, record probing, file naming, index files, an mmap wrapper and the directory lock.
//
// Record (8-byte aligned, little endian, host must be little endian):
//   off 0 u32 clen   committed length field, written LAST with release. clen = payload_len + 1, 0 = uncommitted.
//                    (Deviation from "len = payload bytes": a zero-length payload needs a non-zero commit marker.)
//   off 4 u32 crc    crc32c over bytes [8, 32 + payload_len)
//   off 8 u16 type, off 10 u16 ver (0 is invalid), off 12 u32 reserved(0), off 16 u64 seq, off 24 i64 ts
//   off 32 payload, then zero padding to a multiple of 8
// Segment file "seg-<first_seq:016x>.mjl": 64-byte header, then records. The header is
//   magic "MERJNL01" (written last, release), u32 version=1, u32 seg_no, u64 first_seq, u64 capacity,
//   u32 index_every, u32 crc32c of bytes [8, 36), rest 0.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::journal {

static_assert(std::endian::native == std::endian::little, "journal: little-endian hosts only");

inline constexpr std::size_t kSegmentHeaderBytes = 64;
inline constexpr std::size_t kRecordHeaderBytes = 32;
inline constexpr std::uint32_t kFormatVersion = 1;
inline constexpr std::uint32_t kDefaultIndexEvery = 1024;
inline constexpr std::uint64_t kMinSegmentBytes = 128;

constexpr std::uint64_t pad8(std::uint64_t n) noexcept { return (n + 7u) & ~std::uint64_t{7}; }
// Bytes a record with this payload length occupies in a segment (header + payload + padding).
constexpr std::uint64_t record_bytes(std::uint64_t payload_len) noexcept { return kRecordHeaderBytes + pad8(payload_len); }

struct SegmentHeader {
    std::uint32_t version = kFormatVersion, seg_no = 0;
    Seq first_seq = 1;
    std::uint64_t capacity = 0;
    std::uint32_t index_every = kDefaultIndexEvery;
};
// Fills the 64 bytes at dst; the magic word is stored last with release so a concurrent reader never sees a valid
// magic with a half-written header.
void encode_segment_header(std::byte* dst, const SegmentHeader& h) noexcept;
// False if the magic, header CRC or version is wrong, or first_seq/index_every is 0, or capacity is below the
// minimum or not a multiple of 8. Loads the magic with acquire.
bool decode_segment_header(const std::byte* src, SegmentHeader& out) noexcept;

// ---- records ----
enum class RecordStatus : std::uint8_t { Ok, Empty, Overrun, BadCrc, BadSeq, BadVersion };
struct RecordProbe {
    RecordStatus status = RecordStatus::Empty;
    std::uint32_t payload_len = 0;  // valid for every status except Empty
};
// Validates the record at byte `off` of a segment image of `cap` usable bytes, in the order of the recovery rules:
// clen == 0 (Empty, also when fewer than 32 bytes remain), record does not fit (Overrun), crc (BadCrc, skipped if
// !verify_crc), seq != expect_seq (BadSeq), ver == 0 (BadVersion). Never reads outside [seg, seg + cap).
RecordProbe probe_record(const std::byte* seg, std::uint64_t cap, std::uint64_t off, Seq expect_seq,
                         bool verify_crc = true) noexcept;
// crc32c over [8, 32 + payload_len) of the record at `rec`.
std::uint32_t record_crc(const std::byte* rec, std::uint32_t payload_len) noexcept;
// Write protocol, step 1: every field except clen, the payload, the zero padding, then crc. The record stays
// uncommitted (probe says Empty). Step 2, commit_record: the release store of clen. A record is visible to
// readers only after step 2.
void write_record_body(std::byte* rec, std::uint16_t type, std::uint16_t ver, Seq seq, Ts ts,
                       std::span<const std::byte> payload) noexcept;
void commit_record(std::byte* rec, std::uint32_t payload_len) noexcept;

// ---- files ----
std::string segment_file_name(Seq first_seq);  // seg-<016x>.mjl
std::string index_file_name(Seq first_seq);    // seg-<016x>.idx
bool parse_segment_file_name(std::string_view name, Seq& first_seq);
std::string index_path_for(const std::string& segment_path);
struct SegmentFile {
    Seq first_seq = 0;
    std::string path;
};
std::vector<SegmentFile> list_segments(const std::string& dir);  // *.mjl only (never *.orphan), by first_seq

struct IndexEntry {
    std::uint64_t seq = 0, offset = 0;
    friend bool operator==(const IndexEntry&, const IndexEntry&) = default;
};
std::vector<IndexEntry> read_index(const std::string& path);  // empty if missing; a trailing partial entry is dropped
bool write_index(const std::string& path, std::span<const IndexEntry> entries);

// mmap wrapper (MAP_SHARED, whole file). Move only.
namespace detail {
class Mapping {
  public:
    Mapping() = default;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    Mapping(Mapping&& o) noexcept : p_(o.p_), n_(o.n_) { o.p_ = nullptr; o.n_ = 0; }
    Mapping& operator=(Mapping&& o) noexcept;
    ~Mapping() { reset(); }
    bool open(const std::string& path, bool writable);  // false if missing, empty or mmap fails
    void reset() noexcept;
    const std::byte* data() const noexcept { return p_; }
    std::byte* mut() const noexcept { return p_; }
    std::size_t size() const noexcept { return n_; }
    explicit operator bool() const noexcept { return p_ != nullptr; }
    void sync_async(std::size_t len) const noexcept;  // msync(MS_ASYNC)

  private:
    std::byte* p_ = nullptr;
    std::size_t n_ = 0;
};

// flock(LOCK_EX | LOCK_NB) on <dir>/LOCK. The lock lives as long as the object.
class DirLock {
  public:
    static std::optional<DirLock> try_lock(const std::string& dir);
    DirLock(DirLock&& o) noexcept : fd_(o.fd_) { o.fd_ = -1; }
    DirLock& operator=(DirLock&& o) noexcept;
    DirLock(const DirLock&) = delete;
    DirLock& operator=(const DirLock&) = delete;
    ~DirLock();

  private:
    explicit DirLock(int fd) : fd_(fd) {}
    int fd_ = -1;
};
}  // namespace detail

}  // namespace meridian::journal
