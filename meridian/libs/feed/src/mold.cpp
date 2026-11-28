#include "meridian/feed/mold.hpp"

#include <cstring>
#include <limits>

#include "meridian/core/bytes.hpp"

namespace meridian::feed {

std::size_t mold_encode(const MoldHeader& h, std::span<const std::span<const std::byte>> msgs, std::span<std::byte> out) {
    const bool end = h.count == kMoldEndOfSession;
    if (end ? !msgs.empty() : msgs.size() != h.count) return 0;
    std::size_t need = kMoldHeaderBytes;
    for (const auto& m : msgs) {
        if (m.size() > 0xFFFF) return 0;
        need += 2 + m.size();
    }
    if (out.size() < need) return 0;
    std::byte* p = out.data();
    std::memcpy(p, h.session, 10);
    core::store_be64(p + 10, h.seq);
    core::store_be16(p + 18, h.count);
    std::size_t off = kMoldHeaderBytes;
    for (const auto& m : msgs) {
        core::store_be16(p + off, static_cast<std::uint16_t>(m.size()));
        off += 2;
        if (!m.empty()) std::memcpy(p + off, m.data(), m.size());
        off += m.size();
    }
    return need;
}

DecodeResult mold_decode(std::span<const std::byte> pkt, MoldHeader& h,
                         const std::function<void(std::span<const std::byte>)>& on_msg) {
    if (pkt.size() < kMoldHeaderBytes) return {DecodeError::Truncated, 0};
    std::memcpy(h.session, pkt.data(), 10);
    h.seq = core::load_be64(pkt.data() + 10);
    h.count = core::load_be16(pkt.data() + 18);
    const std::size_t n = h.count == kMoldEndOfSession ? 0 : h.count;
    std::size_t off = kMoldHeaderBytes;
    for (std::size_t i = 0; i < n; ++i) {
        if (pkt.size() - off < 2) return {DecodeError::Truncated, 0};
        const std::size_t len = core::load_be16(pkt.data() + off);
        off += 2;
        if (pkt.size() - off < len) return {DecodeError::Truncated, 0};
        off += len;
    }
    if (off != pkt.size()) return {DecodeError::BadLength, 0};
    std::size_t at = kMoldHeaderBytes;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t len = core::load_be16(pkt.data() + at);
        on_msg(pkt.subspan(at + 2, len));
        at += 2 + len;
    }
    return {DecodeError::None, off};
}

std::optional<MoldGapTracker::Gap> MoldGapTracker::on_packet(const MoldHeader& h) {
    const std::uint64_t n = h.count == kMoldEndOfSession ? 0 : h.count;
    std::optional<Gap> gap;
    if (h.seq > expected_) gap = Gap{expected_, h.seq - 1};
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t next = h.seq > kMax - n ? kMax : h.seq + n;  // saturate: hostile sequence numbers
    if (next > expected_) expected_ = next;
    return gap;
}

}  // namespace meridian::feed
