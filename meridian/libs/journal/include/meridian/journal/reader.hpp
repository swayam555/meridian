// Journal reader. Works on a journal that a Writer (this or another process) is still appending to: a record is
// visible only after the acquire load of its clen sees the writer's release store. Every record returned has been
// validated (clen, fit, CRC, seq continuity, ver != 0); the first record that fails ends the stream (next() == false),
// the reader never skips past damage.
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "meridian/core/types.hpp"

namespace meridian::journal {

struct RecordView {
    std::uint16_t type = 0, ver = 0;
    Seq seq = 0;
    Ts ts = 0;
    std::span<const std::byte> payload;  // points into the mapped segment: valid until the next next()/seek()/rewind()
};

class Reader {
  public:
    // std::nullopt if `dir` is not a directory. A directory without segments opens as an empty journal.
    static std::optional<Reader> open(const std::string& dir);

    // Next committed record; false at the end of the committed data (a later call may succeed once the writer has
    // appended more, including in a newly rolled segment).
    bool next(RecordView& out);
    // Positions the reader so the next next() returns record `seq` (index + linear scan). False if seq is not
    // present; the position is then unspecified until the next seek() or rewind().
    bool seek(Seq seq);
    void rewind();  // back to the first record
    Seq first_seq() const;  // first_seq of the first segment, 0 if there is none
    Seq last_seq() const;   // last committed record, first_seq()-1 style: 0 if the journal holds no record

    ~Reader();
    Reader(Reader&&) noexcept;
    Reader& operator=(Reader&&) noexcept;
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

  private:
    struct Impl;
    explicit Reader(std::unique_ptr<Impl> p) noexcept;
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::journal
