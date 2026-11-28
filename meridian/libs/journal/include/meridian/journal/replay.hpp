// Replay / snapshot protocol and the KV test state machine (ARCHITECTURE 6.2).
#pragma once
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "meridian/core/types.hpp"
#include "meridian/journal/reader.hpp"

namespace meridian::journal {

class StateMachine {
  public:
    virtual ~StateMachine() = default;
    virtual void apply(const RecordView& r) = 0;
    virtual void save(std::vector<std::byte>& out) const = 0;  // appends the serialised state to `out`
    virtual void load(std::span<const std::byte> in) = 0;      // replaces the state; throws std::invalid_argument if malformed
    virtual std::uint64_t state_hash() const = 0;
};

struct ReplayResult {
    Seq first = 0, last = 0;  // first/last record applied (0 if none)
    std::uint64_t records = 0;
    std::uint64_t state_hash = 0;  // sm.state_hash() after the last applied record
};
// Applies every record with from <= seq <= to, in order, then reports sm.state_hash(). The reader is repositioned
// (rewind, or seek(from) when from is past the first record). If from is beyond the committed data nothing is applied.
ReplayResult replay(Reader& r, StateMachine& sm, Seq from = 0, Seq to = std::numeric_limits<Seq>::max());

struct Snapshot {
    Seq at = 0;
    std::vector<std::byte> state;
    std::uint64_t state_hash = 0;
};
// State of `sm` after applying records up to and including `at` (the caller guarantees that is where sm is).
Snapshot take_snapshot(const StateMachine& sm, Seq at);
// File: "MERSNP01", u64 at, u64 state_hash, u64 state_len, state bytes, u32 crc32c of everything before it.
// Written to <path>.tmp and renamed, so a crash never leaves a half snapshot under `path`. Throws on I/O failure.
void write_snapshot(const std::string& path, const Snapshot&);
// nullopt if the file is missing, truncated or fails its checks (magic, length, CRC).
std::optional<Snapshot> read_snapshot(const std::string& path);

// map<u64,i64> with an applied counter. Record type kType, payload 24 bytes little endian:
//   u8 op (1 set, 2 add (wrapping), 3 erase), 7 zero bytes, u64 key, i64 value.
// Other record types and unknown ops are counted in ignored() and change nothing else.
class KvStateMachine final : public StateMachine {
  public:
    static constexpr std::uint16_t kType = 1;
    static constexpr std::uint16_t kVer = 1;
    enum Op : std::uint8_t { Set = 1, Add = 2, Erase = 3 };
    static constexpr std::size_t kPayloadBytes = 24;
    static std::array<std::byte, kPayloadBytes> encode(Op op, std::uint64_t key, std::int64_t value) noexcept;

    void apply(const RecordView& r) override;
    void save(std::vector<std::byte>& out) const override;
    void load(std::span<const std::byte> in) override;
    // FNV-1a 64 (core::StateHasher) over: applied, ignored, size, then (key, value) in key order.
    std::uint64_t state_hash() const override;

    const std::map<std::uint64_t, std::int64_t>& data() const noexcept { return m_; }
    std::uint64_t applied() const noexcept { return applied_; }
    std::uint64_t ignored() const noexcept { return ignored_; }

  private:
    std::map<std::uint64_t, std::int64_t> m_;
    std::uint64_t applied_ = 0, ignored_ = 0;
};

}  // namespace meridian::journal
