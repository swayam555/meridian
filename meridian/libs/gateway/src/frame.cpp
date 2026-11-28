#include "meridian/gateway/frame.hpp"

#include <algorithm>

#include "meridian/core/bytes.hpp"
#include "meridian/core/crc32c.hpp"
#include "meridian/gateway/messages.hpp"

namespace meridian::gateway {

const char* to_string(ParseError e) noexcept {
    switch (e) {
        case ParseError::None: return "None";
        case ParseError::NeedMore: return "NeedMore";
        case ParseError::TooShort: return "TooShort";
        case ParseError::TooLong: return "TooLong";
        case ParseError::BadCrc: return "BadCrc";
        case ParseError::BadVersion: return "BadVersion";
        case ParseError::UnknownType: return "UnknownType";
        case ParseError::BadPayload: return "BadPayload";
    }
    return "?";
}

std::size_t FrameParser::feed(std::span<const std::byte> bytes) {
    if (failed()) return bytes.size();
    // Compact lazily: when the consumed prefix dominates, or when the new bytes would not fit.
    if (head_ > 0 && (head_ >= buf_.size() - head_ || buf_.size() + bytes.size() > buf_.capacity())) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(head_));
        head_ = 0;
    }
    const std::size_t room = kMaxBuffer - buf_.size();
    const std::size_t n = std::min(bytes.size(), room);
    const std::size_t need = buf_.size() + n;
    if (need > buf_.capacity()) buf_.reserve(std::min(std::max(buf_.capacity() * 2, need), kMaxBuffer));
    buf_.insert(buf_.end(), bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
    return n;
}

ParseError FrameParser::fail(ParseError e) {
    fatal_ = e;
    buf_.clear();
    head_ = 0;
    return e;
}

ParseError FrameParser::next(FrameHeader& h, std::span<const std::byte>& payload) {
    payload = {};
    if (failed()) return fatal_;
    const std::size_t have = buffered();
    if (have < 4) return ParseError::NeedMore;
    const std::byte* p = buf_.data() + head_;
    const std::uint32_t len = core::load_le32(p);
    h = FrameHeader{};
    h.length = len;
    if (len < kMinFrame) return fail(ParseError::TooShort);
    if (len > kMaxFrame) return fail(ParseError::TooLong);
    if (have < len) return ParseError::NeedMore;
    h.type = static_cast<MsgType>(core::load_le16(p + 4));
    h.version = core::load_le16(p + 6);
    h.seq = core::load_le64(p + 8);
    if (core::crc32c({p + 4, len - 8}) != core::load_le32(p + len - 4)) return fail(ParseError::BadCrc);
    if (h.version != kProtocolVersion) return fail(ParseError::BadVersion);
    payload = {p + kHeaderBytes, len - kMinFrame};
    head_ += len;
    if (!known_type(h.type)) return ParseError::UnknownType;
    if (!payload_size_ok(h.type, payload.size())) return ParseError::BadPayload;
    return ParseError::None;
}

std::size_t encode_frame(MsgType type, std::uint16_t version, Seq seq, std::span<const std::byte> payload,
                         std::vector<std::byte>& out) {
    if (payload.size() > kMaxFrame - kMinFrame) return 0;
    const std::size_t len = kMinFrame + payload.size();
    const std::size_t at = out.size();
    out.resize(at + kHeaderBytes);
    std::byte* p = out.data() + at;
    core::store_le32(p, static_cast<std::uint32_t>(len));
    core::store_le16(p + 4, static_cast<std::uint16_t>(type));
    core::store_le16(p + 6, version);
    core::store_le64(p + 8, seq);
    out.insert(out.end(), payload.begin(), payload.end());
    const std::uint32_t crc = core::crc32c({out.data() + at + 4, len - 8});
    out.resize(at + len);
    core::store_le32(out.data() + at + len - 4, crc);
    return len;
}

}  // namespace meridian::gateway
