// MoldUDP64 packet framing (no sockets, no retransmission) and sequence gap tracking.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

#include "meridian/feed/itch_codec.hpp"

namespace meridian::feed {

inline constexpr std::size_t kMoldHeaderBytes = 20;
inline constexpr std::uint16_t kMoldHeartbeat = 0;
inline constexpr std::uint16_t kMoldEndOfSession = 0xFFFF;

struct MoldHeader {
    char session[10]{};
    std::uint64_t seq = 0;  // sequence number of the first message in the packet
    std::uint16_t count = 0;
    friend bool operator==(const MoldHeader&, const MoldHeader&) = default;
};

// Writes header + [u16 BE length][payload] blocks. h.count must equal msgs.size() (< 0xFFFF), or be 0xFFFF with no
// messages. Returns the packet size, or 0 if the arguments are inconsistent, a message exceeds 65535 bytes, or `out`
// is too small.
std::size_t mold_encode(const MoldHeader& h, std::span<const std::span<const std::byte>> msgs, std::span<std::byte> out);
// All-or-nothing: the whole packet is validated before on_msg is called. Truncated if the header or a block runs past
// the packet; BadLength if bytes remain after the last block. consumed = packet size on success.
DecodeResult mold_decode(std::span<const std::byte> pkt, MoldHeader& h,
                         const std::function<void(std::span<const std::byte>)>& on_msg);

class MoldGapTracker {
  public:
    explicit MoldGapTracker(std::uint64_t expected = 1) : expected_(expected) {}
    struct Gap {
        std::uint64_t from, to;  // inclusive range of sequence numbers never seen
    };
    // A packet starting beyond `expected` reports the skipped range once. Old or duplicate packets change nothing.
    std::optional<Gap> on_packet(const MoldHeader& h);
    std::uint64_t expected() const { return expected_; }

  private:
    std::uint64_t expected_;
};

}  // namespace meridian::feed
