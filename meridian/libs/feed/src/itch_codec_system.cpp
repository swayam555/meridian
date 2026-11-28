// Length table and encoders for the administrative / stock-state messages.
#include "itch_wire.hpp"

namespace meridian::feed {

std::size_t message_length(char type) {
    // The published TotalView-ITCH 5.0 lengths, kept as a literal table, independent of the struct definitions.
    switch (type) {
        case 'S': return 12;
        case 'R': return 39;
        case 'H': return 25;
        case 'Y': return 20;
        case 'L': return 26;
        case 'V': return 35;
        case 'W': return 12;
        case 'K': return 28;
        case 'J': return 35;
        case 'h': return 21;
        case 'O': return 48;
        case 'A': return 36;
        case 'F': return 40;
        case 'E': return 31;
        case 'C': return 36;
        case 'X': return 23;
        case 'D': return 19;
        case 'U': return 35;
        case 'P': return 44;
        case 'Q': return 40;
        case 'B': return 19;
        case 'I': return 50;
        case 'N': return 20;
        default: return 0;
    }
}

std::size_t field_size_sum(char type) {
    switch (type) {
#define MERIDIAN_X(Name, Type, Method) \
    case Type: return detail::body_size<Name>();
        MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
        default: return 0;
    }
}

std::size_t encode(const SystemEvent& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const StockDirectory& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const TradingAction& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const RegSho& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const MarketParticipant& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const MwcbDecline& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const MwcbStatus& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const IpoQuoting& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const Luld& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const OperationalHalt& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }
std::size_t encode(const DirectListing& m, std::span<std::byte> out) { return detail::encode_msg(m, out); }

}  // namespace meridian::feed
