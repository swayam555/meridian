// ITCH encode / decode. decode_one never reads past in.size().
#pragma once
#include <cstddef>
#include <span>

#include "meridian/feed/itch_types.hpp"

namespace meridian::feed {

// Total length including the type byte (the specification table); 0 if the type is unknown.
std::size_t message_length(char type);
// 11 header bytes plus the sum of the struct's body field sizes; 0 if unknown. Must equal message_length.
std::size_t field_size_sum(char type);

class Handler {  // one virtual per message type; the default ignores it
  public:
    virtual ~Handler() = default;
#define MERIDIAN_X(Name, Type, Method) \
    virtual void Method(const Name&) {}
    MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
    virtual void on_unknown(char /*type*/, std::span<const std::byte> /*rest*/) {}
};

// BadLength is only produced by framed readers (a frame whose size differs from message_length).
// BadField: a buy/sell indicator other than 'B' or 'S' (types A, F, P).
enum class DecodeError { None, Truncated, UnknownType, BadLength, BadField };
const char* to_string(DecodeError);

struct DecodeResult {
    DecodeError err = DecodeError::None;
    std::size_t consumed = 0;  // None / BadField: the message length; otherwise 0
};

// Decodes the message that starts at in[0]. An unknown type calls on_unknown with the whole remaining input.
DecodeResult decode_one(std::span<const std::byte> in, Handler& h);

// Return the bytes written, or 0 if `out` is too small. The wire type byte is the struct's own kType (h.type is not
// read), and ts_ns is truncated to 48 bits.
#define MERIDIAN_X(Name, Type, Method) std::size_t encode(const Name&, std::span<std::byte> out);
MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X

}  // namespace meridian::feed
