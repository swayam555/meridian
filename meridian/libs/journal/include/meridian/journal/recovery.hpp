// Journal recovery (WORKPLAN WP-04 rules). Scan every segment from offset 64 and stop at the first record where
// clen == 0, the record does not fit, the CRC differs, seq != previous + 1, or ver == 0. Zero the bytes from there
// to the end of that segment (truncated_bytes counts the non-zero bytes discarded, measured up to the last non-zero
// byte), rename every later segment (and its .idx) to *.orphan (never delete), and rebuild any .idx that is
// missing or differs from the index a clean scan produces.
#pragma once
#include <cstdint>
#include <string>

#include "meridian/core/types.hpp"

namespace meridian::journal {

struct RecoveryReport {
    std::uint64_t segments = 0;         // segments kept
    std::uint64_t records = 0;          // valid records in the kept segments
    Seq last_seq = 0;                   // 0 if the journal holds no record
    std::uint64_t truncated_bytes = 0;  // non-zero bytes discarded after the first bad record
    bool had_torn_tail = false;         // stop reason: uncommitted len with data behind it, record overrun, ver == 0
    bool had_crc_error = false;         // stop reason: CRC mismatch or seq discontinuity
    bool index_rebuilt = false;         // some .idx was missing or inconsistent and was regenerated
    std::uint64_t orphaned = 0;         // segments renamed to *.orphan
};

// Scan + repair. Takes the directory lock: throws std::runtime_error if a Writer holds it. A missing directory
// yields an empty report.
RecoveryReport recover(const std::string& dir);
// Read-only dry run of recover(): same report (index_rebuilt = "would rebuild"), no file is modified, no lock.
RecoveryReport verify(const std::string& dir);

namespace detail {
struct TailInfo {
    bool present = false;       // false: no segment survived
    std::string path;           // path of the last kept segment
    Seq first_seq = 0;
    std::uint64_t capacity = 0;
    std::uint64_t end_offset = 0;  // where the next record goes
    Seq next_seq = 1;
    std::uint32_t index_every = 1024;
    std::uint64_t index_entries = 0;
};
// The lock must already be held by the caller (Writer::open) or the run must be a dry run.
RecoveryReport recover_dir(const std::string& dir, bool repair, TailInfo* tail);
}  // namespace detail

}  // namespace meridian::journal
