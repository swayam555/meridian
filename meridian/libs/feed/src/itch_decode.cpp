// decode_one: length check first, then fixed-offset field loads, then the handler.
#include "itch_wire.hpp"

namespace meridian::feed {

namespace {
bool fields_ok(const AddOrder& m) { return m.side == 'B' || m.side == 'S'; }
bool fields_ok(const AddOrderMpid& m) { return m.side == 'B' || m.side == 'S'; }
bool fields_ok(const Trade& m) { return m.side == 'B' || m.side == 'S'; }
template <class M>
bool fields_ok(const M&) {
    return true;
}

template <class M, class Fn>
DecodeResult decode_as(const std::byte* p, std::size_t len, Handler& h, Fn method) {
    M m;
    m.h.type = M::kType;
    m.h.locate = core::load_be16(p + 1);
    m.h.tracking = core::load_be16(p + 3);
    m.h.ts_ns = core::load_be48(p + 5);
    detail::Reader r{p + kHeaderBytes};
    M::body(m, r);
    if (!fields_ok(m)) return {DecodeError::BadField, len};
    (h.*method)(m);
    return {DecodeError::None, len};
}
}  // namespace

const char* to_string(DecodeError e) {
    switch (e) {
        case DecodeError::None: return "None";
        case DecodeError::Truncated: return "Truncated";
        case DecodeError::UnknownType: return "UnknownType";
        case DecodeError::BadLength: return "BadLength";
        case DecodeError::BadField: return "BadField";
    }
    return "?";
}

DecodeResult decode_one(std::span<const std::byte> in, Handler& h) {
    if (in.empty()) return {DecodeError::Truncated, 0};
    const char type = static_cast<char>(in[0]);
    const std::size_t len = message_length(type);
    if (len == 0) {
        h.on_unknown(type, in);
        return {DecodeError::UnknownType, 0};
    }
    if (in.size() < len) return {DecodeError::Truncated, 0};
    switch (type) {
#define MERIDIAN_X(Name, Type, Method) \
    case Type: return decode_as<Name>(in.data(), len, h, &Handler::Method);
        MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
        default: return {DecodeError::UnknownType, 0};  // unreachable: len != 0
    }
}

}  // namespace meridian::feed
