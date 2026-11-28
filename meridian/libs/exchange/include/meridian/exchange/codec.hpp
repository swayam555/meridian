// Binary command/event codec: little-endian, fixed layout, no padding. A strict prefix of a valid encoding never
// decodes. Bytes beyond the fixed size are ignored by decode, so decode(encode(x)) == x and, for any input that
// decodes, encode(decode(b)) == the first k...Bytes of b.
#pragma once
#include <cstddef>
#include <optional>
#include <span>

#include "meridian/exchange/types.hpp"

namespace meridian::exchange {

inline constexpr std::size_t kCommandBytes = 121;
inline constexpr std::size_t kEventBytes = 146;

// Return the number of bytes written (kCommandBytes / kEventBytes), or 0 if `out` is too small.
std::size_t encode_command(const Command&, std::span<std::byte> out);
std::size_t encode_event(const Event&, std::span<std::byte> out);
// nullopt if the input is shorter than the fixed size or holds an out-of-range enum or a non-0/1 bool.
std::optional<Command> decode_command(std::span<const std::byte>);
std::optional<Event> decode_event(std::span<const std::byte>);

}  // namespace meridian::exchange
