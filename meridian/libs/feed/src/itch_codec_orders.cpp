// Encoders for the order, trade and auction messages.
#include "itch_wire.hpp"

namespace meridian::feed {

std::size_t encode(const AddOrder& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const AddOrderMpid& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OrderExecuted& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OrderExecutedPrice& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OrderCancel& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OrderDelete& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OrderReplace& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const Trade& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const CrossTrade& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const BrokenTrade& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const Noii& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const Rpii& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }

}  // namespace meridian::feed
