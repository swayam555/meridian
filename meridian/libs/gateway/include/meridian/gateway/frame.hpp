// Wire framing (ARCHITECTURE 6.6), little endian:
//   u32 length (whole frame, crc included) | u16 type | u16 version | u64 seq | payload | u32 crc32c(type..payload)
// Header 16 bytes, minimum frame 20, maximum kMaxFrame. The length field is not covered by the CRC.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::gateway {

enum class MsgType : std::uint16_t {
    Hello = 1, HelloAck = 2, Logon = 3, LogonAck = 4, Logout = 5, Heartbeat = 6, ResendRequest = 7, SequenceReset = 8,
    NewOrder = 20, Cancel = 21, Modify = 22, Ack = 30, Reject = 31, Fill = 32, CancelAck = 33, ReplaceAck = 34,
    MarketData = 40,  // payload = one ITCH message
    SessionReject = 50
};

inline constexpr std::uint16_t kProtocolVersion = 1;
inline constexpr std::size_t kHeaderBytes = 16;
inline constexpr std::size_t kMinFrame = 20;
inline constexpr std::size_t kMaxFrame = std::size_t{1} << 20;
inline constexpr std::size_t kReadChunk = 64 * 1024;

struct FrameHeader {
    std::uint32_t length = 0;
    MsgType type = MsgType::Heartbeat;
    std::uint16_t version = kProtocolVersion;
    Seq seq = 0;
    friend bool operator==(const FrameHeader&, const FrameHeader&) = default;
};

// TooShort, TooLong, BadCrc and BadVersion are fatal: the stream cannot be trusted any more, so the parser discards
// its buffer and returns the same error for ever (the connection must be dropped).
// UnknownType and BadPayload (wrong payload size for the type) describe one CRC-valid frame: the header and payload
// are filled, the frame is consumed and parsing continues.
enum class ParseError { None, NeedMore, TooShort, TooLong, BadCrc, BadVersion, UnknownType, BadPayload };

constexpr bool is_fatal(ParseError e) noexcept {
    return e == ParseError::TooShort || e == ParseError::TooLong || e == ParseError::BadCrc || e == ParseError::BadVersion;
}
const char* to_string(ParseError) noexcept;

// Incremental parser: any byte chunking yields the identical frame sequence.
class FrameParser {
  public:
    static constexpr std::size_t kMaxBuffer = kMaxFrame + kReadChunk;  // hard bound on the buffer allocation

    // Appends bytes and returns how many were taken. Fewer than bytes.size() only when the buffer is full, which
    // cannot happen if next() is drained to NeedMore after every feed of at most kReadChunk bytes. After a fatal
    // error the input is discarded (the whole size is returned).
    std::size_t feed(std::span<const std::byte> bytes);
    // `payload` is valid until the next feed() or next().
    ParseError next(FrameHeader& h, std::span<const std::byte>& payload);
    std::size_t buffered() const noexcept { return buf_.size() - head_; }
    std::size_t capacity() const noexcept { return buf_.capacity(); }
    bool failed() const noexcept { return fatal_ != ParseError::None; }

  private:
    ParseError fail(ParseError e);
    std::vector<std::byte> buf_;
    std::size_t head_ = 0;
    ParseError fatal_ = ParseError::None;
};

// Appends one frame to `out` and returns its length, or 0 (nothing appended) if it would exceed kMaxFrame.
std::size_t encode_frame(MsgType type, std::uint16_t version, Seq seq, std::span<const std::byte> payload,
                         std::vector<std::byte>& out);

}  // namespace meridian::gateway
