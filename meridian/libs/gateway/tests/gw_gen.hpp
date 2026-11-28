// Seeded message and frame generators shared by the gateway tests and fuzz targets.
#pragma once
#include <cstring>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/gateway/frame.hpp"
#include "meridian/gateway/messages.hpp"

namespace gwtest {
using namespace meridian;
using namespace meridian::gateway;
using Bytes = std::vector<std::byte>;

inline constexpr MsgType kAllTypes[] = {
    MsgType::Hello,     MsgType::HelloAck,      MsgType::Logon,         MsgType::LogonAck,  MsgType::Logout,
    MsgType::Heartbeat, MsgType::ResendRequest, MsgType::SequenceReset, MsgType::NewOrder,  MsgType::Cancel,
    MsgType::Modify,    MsgType::Ack,           MsgType::Reject,        MsgType::Fill,      MsgType::CancelAck,
    MsgType::ReplaceAck, MsgType::MarketData,   MsgType::SessionReject};

inline NewOrderMsg order(ClientOrderId cl, Side side = Side::Buy, Px px = 100, Qty qty = 5, SymbolId sym = 1) {
    NewOrderMsg m;
    m.cl_id = cl, m.sym = sym, m.side = side, m.px = px, m.qty = qty;
    return m;
}

// A valid payload for the type with recognisable contents.
inline Bytes sample_payload(MsgType t) {
    auto of = [](const Payload& p) { return Bytes(p.view().begin(), p.view().end()); };
    switch (t) {
        case MsgType::Hello: return of(encode(HelloMsg{}));
        case MsgType::HelloAck: return of(encode(HelloAckMsg{1'000'000'000, 3'000'000'000}));
        case MsgType::Logon: return of(encode(make_logon(7, "alice")));
        case MsgType::LogonAck: return of(encode(LogonAckMsg{7, 3}));
        case MsgType::Logout:
        case MsgType::Heartbeat: return {};
        case MsgType::ResendRequest: return of(encode(ResendRequestMsg{2, 9}));
        case MsgType::SequenceReset: return of(encode(SequenceResetMsg{11}));
        case MsgType::NewOrder: return of(encode(order(42)));
        case MsgType::Cancel: return of(encode(CancelMsg{43, 1, 1}));
        case MsgType::Modify: return of(encode(ModifyMsg{44, 1, 101, 3, 1}));
        case MsgType::Ack: return of(encode(AckMsg{42, 1, 1, Side::Buy, 100, 5, 5}));
        case MsgType::Reject: return of(encode(RejectMsg{42, 0, MsgType::NewOrder, 4}));
        case MsgType::Fill: return of(encode(FillMsg{1, 1, 1, Side::Sell, 100, 2, kFillMaker}));
        case MsgType::CancelAck: return of(encode(CancelAckMsg{42, 1, 5, 0, exchange::CancelReason::User}));
        case MsgType::ReplaceAck: return of(encode(ReplaceAckMsg{42, 1, 101, 3, 3}));
        case MsgType::MarketData: return Bytes(23, std::byte{'D'});
        case MsgType::SessionReject: return of(encode(SessionRejectMsg{SessionRejectReason::BadPayload, 5}));
    }
    return {};
}

inline Bytes frame(MsgType t, Seq seq, const Bytes& payload, std::uint16_t version = kProtocolVersion) {
    Bytes out;
    encode_frame(t, version, seq, payload, out);
    return out;
}
inline Bytes frame(MsgType t, Seq seq) { return frame(t, seq, sample_payload(t)); }

inline void append(Bytes& to, const Bytes& more) { to.insert(to.end(), more.begin(), more.end()); }

}  // namespace gwtest
