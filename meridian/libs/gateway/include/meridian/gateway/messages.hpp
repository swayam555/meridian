// Payload codecs. Every message except MarketData has a fixed little-endian layout; decode() needs the exact size and
// in-range enum values.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "meridian/core/types.hpp"
#include "meridian/exchange/types.hpp"
#include "meridian/gateway/frame.hpp"

namespace meridian::gateway {

inline constexpr std::size_t kMaxPayload = 64;  // every Meridian payload, MarketData included, fits
inline constexpr std::size_t kUserBytes = 16;

struct Payload {
    std::array<std::byte, kMaxPayload> data{};
    std::uint8_t size = 0;
    std::span<const std::byte> view() const noexcept { return {data.data(), size}; }
};

struct HelloMsg { std::uint16_t protocol = kProtocolVersion; };
struct HelloAckMsg { Ts heartbeat_ns = 0, timeout_ns = 0; };
struct LogonMsg {
    OwnerId owner = 0;
    std::array<char, kUserBytes> user{};  // NUL padded, not necessarily NUL terminated
};
struct LogonAckMsg {
    OwnerId owner = 0;
    Seq next_in_seq = 0;  // the seq the server expects next
};
struct ResendRequestMsg { Seq from = 0, to = 0; };  // to = 0: everything from `from`
struct SequenceResetMsg { Seq new_seq = 0; };

struct NewOrderMsg {
    ClientOrderId cl_id = 0;
    SymbolId sym = 0;
    Side side = Side::Buy;
    exchange::OrdType type = exchange::OrdType::Limit;
    exchange::Tif tif = exchange::Tif::Day;
    Px px = kNoPx, stop_px = kNoPx;
    Qty qty = 0, display_qty = 0;
    exchange::PegRef peg = exchange::PegRef::None;
    Px peg_offset = 0;
    exchange::StpMode stp = exchange::StpMode::None;
    std::uint16_t flags = 0;
    std::uint32_t stp_group = 0;  // addition to ARCHITECTURE 6.6; STP needs a non-zero group
    friend bool operator==(const NewOrderMsg&, const NewOrderMsg&) = default;
};
struct CancelMsg {
    ClientOrderId cl_id = 0;  // id of this request, echoed in a Reject
    OrderId order_id = 0;
    SymbolId sym = 0;
    friend bool operator==(const CancelMsg&, const CancelMsg&) = default;
};
struct ModifyMsg {
    ClientOrderId cl_id = 0;
    OrderId order_id = 0;
    Px px = 0;
    Qty qty = 0;  // new total remaining; <= 0 cancels
    SymbolId sym = 0;
    friend bool operator==(const ModifyMsg&, const ModifyMsg&) = default;
};
struct AckMsg {
    ClientOrderId cl_id = 0;
    OrderId order_id = 0;
    SymbolId sym = 0;
    Side side = Side::Buy;
    Px px = 0;
    Qty qty = 0, leaves = 0;
    friend bool operator==(const AckMsg&, const AckMsg&) = default;
};

// RejectMsg::reason holds an exchange::Reject value, or one of these gateway codes.
inline constexpr std::uint16_t kRejectDuplicateClId = 100;
struct RejectMsg {
    ClientOrderId cl_id = 0;
    OrderId order_id = 0;
    MsgType request = MsgType::NewOrder;  // which request was refused
    std::uint16_t reason = 0;
    friend bool operator==(const RejectMsg&, const RejectMsg&) = default;
};

inline constexpr std::uint8_t kFillMaker = 1, kFillDone = 2, kFillAuction = 4;
struct FillMsg {
    OrderId order_id = 0;
    Seq match_seq = 0;
    SymbolId sym = 0;
    Side side = Side::Buy;
    Px px = 0;
    Qty qty = 0;
    std::uint8_t flags = 0;
    friend bool operator==(const FillMsg&, const FillMsg&) = default;
};
struct CancelAckMsg {
    ClientOrderId cl_id = 0;  // the cancelled order's cl_id
    OrderId order_id = 0;
    Qty qty = 0, leaves = 0;  // quantity removed, quantity left
    exchange::CancelReason reason = exchange::CancelReason::User;
    friend bool operator==(const CancelAckMsg&, const CancelAckMsg&) = default;
};
struct ReplaceAckMsg {
    ClientOrderId cl_id = 0;
    OrderId order_id = 0;
    Px px = 0;
    Qty qty = 0, leaves = 0;
    friend bool operator==(const ReplaceAckMsg&, const ReplaceAckMsg&) = default;
};
enum class SessionRejectReason : std::uint16_t {
    NotLoggedOn = 1, BadPayload = 2, UnknownType = 3, UnexpectedType = 4, BadVersion = 5, BadLogon = 6,
    DuplicateOwner = 7, GapOverflow = 8, ResendUnavailable = 9, BadFrame = 10
};
struct SessionRejectMsg {
    SessionRejectReason reason = SessionRejectReason::BadPayload;
    Seq ref_seq = 0;
    friend bool operator==(const SessionRejectMsg&, const SessionRejectMsg&) = default;
};

Payload encode(const HelloMsg&);
Payload encode(const HelloAckMsg&);
Payload encode(const LogonMsg&);
Payload encode(const LogonAckMsg&);
Payload encode(const ResendRequestMsg&);
Payload encode(const SequenceResetMsg&);
Payload encode(const NewOrderMsg&);
Payload encode(const CancelMsg&);
Payload encode(const ModifyMsg&);
Payload encode(const AckMsg&);
Payload encode(const RejectMsg&);
Payload encode(const FillMsg&);
Payload encode(const CancelAckMsg&);
Payload encode(const ReplaceAckMsg&);
Payload encode(const SessionRejectMsg&);

// False (out unspecified) on a wrong size or an out-of-range enum.
bool decode(std::span<const std::byte>, HelloMsg&);
bool decode(std::span<const std::byte>, HelloAckMsg&);
bool decode(std::span<const std::byte>, LogonMsg&);
bool decode(std::span<const std::byte>, LogonAckMsg&);
bool decode(std::span<const std::byte>, ResendRequestMsg&);
bool decode(std::span<const std::byte>, SequenceResetMsg&);
bool decode(std::span<const std::byte>, NewOrderMsg&);
bool decode(std::span<const std::byte>, CancelMsg&);
bool decode(std::span<const std::byte>, ModifyMsg&);
bool decode(std::span<const std::byte>, AckMsg&);
bool decode(std::span<const std::byte>, RejectMsg&);
bool decode(std::span<const std::byte>, FillMsg&);
bool decode(std::span<const std::byte>, CancelAckMsg&);
bool decode(std::span<const std::byte>, ReplaceAckMsg&);
bool decode(std::span<const std::byte>, SessionRejectMsg&);

bool known_type(MsgType) noexcept;
// Fixed size per type; MarketData takes 1..kMaxPayload bytes. False for unknown types.
bool payload_size_ok(MsgType, std::size_t) noexcept;

LogonMsg make_logon(OwnerId, const std::string& user);  // user is truncated to kUserBytes
exchange::NewOrder to_new_order(const NewOrderMsg&, OwnerId);

}  // namespace meridian::gateway
