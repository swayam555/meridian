// Single-writer segmented journal appender (ARCHITECTURE 6.2). Writes go to MAP_SHARED pages; flush() is
// msync(MS_ASYNC). No fsync, so no power-loss durability claim (see LIMITS.md).
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "meridian/core/types.hpp"
#include "meridian/journal/recovery.hpp"

namespace meridian::journal {

struct Options {
    std::string dir;
    std::uint64_t segment_bytes = 64ull << 20;  // fixed at open; rounded down to a multiple of 8, min kMinSegmentBytes
    std::uint32_t index_every = 1024;           // index spacing of new segments (0 = default); old ones keep theirs
    bool msync_on_roll = false;                 // msync(MS_ASYNC) the finished segment when rolling
};

class Writer {
  public:
    // Creates the directory if needed, takes flock(dir/LOCK) (std::nullopt if another Writer holds it), recovers the
    // journal, then positions after the last valid record. Throws std::invalid_argument for bad options and
    // std::runtime_error for I/O failures.
    static std::optional<Writer> open(const Options&, RecoveryReport* rep = nullptr);

    // Appends one record and returns its seq (first record is 1). Returns 0, writing nothing, if the record cannot
    // fit in an empty segment of segment_bytes. Throws std::invalid_argument if ver == 0. A record never straddles
    // segments: when it does not fit in the current one a new segment is created first.
    Seq append(std::uint16_t type, std::uint16_t ver, Ts ts, std::span<const std::byte> payload);
    void flush();  // msync(MS_ASYNC) of the current segment; durability is not claimed
    Seq next_seq() const noexcept;
    std::uint64_t segment_count() const noexcept;  // segments in the journal (kept at open + created since)

    ~Writer();
    Writer(Writer&&) noexcept;
    Writer& operator=(Writer&&) noexcept;
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

  private:
    struct Impl;
    explicit Writer(std::unique_ptr<Impl> p) noexcept;
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::journal
