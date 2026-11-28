#include "meridian/gateway/messages.hpp"

#include <algorithm>

#include "meridian/core/bytes.hpp"

namespace meridian::gateway {
namespace {

// One cursor for each direction so that each layout is written once as a list of fields.
struct Put {
    Payload p;
    void raw(std::uint64_t v, int n) {
        for (int i = 0; i < n; ++i, v >>= 8) p.data[p.size++] = static_cast<std::byte>(v & 0xFFu);
    }
    template <class T>
    void operator()(const T& v) {
        raw(static_cast<std::uint64_t>(v), static_cast<int>(sizeof(T)));
    }
    void operator()(const std::array<char, kUserBytes>& a) {
        for (char c : a) p.data[p.size++] = static_cast<std::byte>(c);
    }
};
struct Get {
    const std::byte* p;
    template <class T>
    void operator()(T& v) {
        v = static_cast<T>(core::detail::load_le(p, static_cast<int>(sizeof(T))));
        p += sizeof(T);
    }
    void operator()(std::array<char, kUserBytes>& a) {
        for (char& c : a) c = static_cast<char>(*p++);
    }
};

template <class M, class F>
void fields(M& m, F&& f) {
    using T = std::remove_const_t<M>;
    if constexpr (std::is_same_v<T, HelloMsg>) f(m.protocol);
    else if constexpr (std::is_same_v<T, HelloAckMsg>) f(m.heartbeat_ns), f(m.timeout_ns);
    else if constexpr (std::is_same_v<T, LogonMsg>) f(m.owner), f(m.user);
    else if constexpr (std::is_same_v<T, LogonAckMsg>) f(m.owner), f(m.next_in_seq);
    else if constexpr (std::is_same_v<T, ResendRequestMsg>) f(m.from), f(m.to);
    else if constexpr (std::is_same_v<T, SequenceResetMsg>) f(m.new_seq);
    else if constexpr (std::is_same_v<T, NewOrderMsg>)
        f(m.cl_id), f(m.sym), f(m.side), f(m.type), f(m.tif), f(m.px), f(m.stop_px), f(m.qty), f(m.display_qty), f(m.peg),
            f(m.peg_offset), f(m.stp), f(m.flags), f(m.stp_group);
    else if constexpr (std::is_same_v<T, CancelMsg>) f(m.cl_id), f(m.order_id), f(m.sym);
    else if constexpr (std::is_same_v<T, ModifyMsg>) f(m.cl_id), f(m.order_id), f(m.px), f(m.qty), f(m.sym);
    else if constexpr (std::is_same_v<T, AckMsg>)
        f(m.cl_id), f(m.order_id), f(m.sym), f(m.side), f(m.px), f(m.qty), f(m.leaves);
    else if constexpr (std::is_same_v<T, RejectMsg>) f(m.cl_id), f(m.order_id), f(m.request), f(m.reason);
    else if constexpr (std::is_same_v<T, FillMsg>)
        f(m.order_id), f(m.match_seq), f(m.sym), f(m.side), f(m.px), f(m.qty), f(m.flags);
    else if constexpr (std::is_same_v<T, CancelAckMsg>) f(m.cl_id), f(m.order_id), f(m.qty), f(m.leaves), f(m.reason);
    else if constexpr (std::is_same_v<T, ReplaceAckMsg>) f(m.cl_id), f(m.order_id), f(m.px), f(m.qty), f(m.leaves);
    else f(m.reason), f(m.ref_seq);  // SessionRejectMsg
}

template <class M>
std::size_t wire_size() {
    static const std::size_t n = [] {
        Put put;
        const M m{};
        fields(m, put);
        return static_cast<std::size_t>(put.p.size);
    }();
    return n;
}

template <class M>
Payload put_all(const M& m) {
    Put put;
    fields(m, put);
    return put.p;
}

template <class M>
bool get_all(std::span<const std::byte> in, M& m) {
    if (in.size() != wire_size<M>()) return false;
    Get get{in.data()};
    fields(m, get);
    return true;
}

}  // namespace

#define MERIDIAN_GW_CODEC(M)                        \
    Payload encode(const M& m) { return put_all(m); } \
    static_assert(true)
MERIDIAN_GW_CODEC(HelloMsg);
MERIDIAN_GW_CODEC(HelloAckMsg);
MERIDIAN_GW_CODEC(LogonMsg);
MERIDIAN_GW_CODEC(LogonAckMsg);
MERIDIAN_GW_CODEC(ResendRequestMsg);
MERIDIAN_GW_CODEC(SequenceResetMsg);
MERIDIAN_GW_CODEC(NewOrderMsg);
MERIDIAN_GW_CODEC(CancelMsg);
MERIDIAN_GW_CODEC(ModifyMsg);
MERIDIAN_GW_CODEC(AckMsg);
MERIDIAN_GW_CODEC(RejectMsg);
MERIDIAN_GW_CODEC(FillMsg);
MERIDIAN_GW_CODEC(CancelAckMsg);
MERIDIAN_GW_CODEC(ReplaceAckMsg);
MERIDIAN_GW_CODEC(SessionRejectMsg);
#undef MERIDIAN_GW_CODEC

bool decode(std::span<const std::byte> in, HelloMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, HelloAckMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, LogonMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, LogonAckMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, ResendRequestMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, SequenceResetMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, CancelMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, ModifyMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, ReplaceAckMsg& m) { return get_all(in, m); }
bool decode(std::span<const std::byte> in, NewOrderMsg& m) {
    return get_all(in, m) && m.side <= Side::Sell && m.type <= exchange::OrdType::Peg && m.tif <= exchange::Tif::AtClose &&
           m.peg <= exchange::PegRef::Mid && m.stp <= exchange::StpMode::Decrement;
}
bool decode(std::span<const std::byte> in, AckMsg& m) { return get_all(in, m) && m.side <= Side::Sell; }
bool decode(std::span<const std::byte> in, RejectMsg& m) { return get_all(in, m) && known_type(m.request); }
bool decode(std::span<const std::byte> in, FillMsg& m) { return get_all(in, m) && m.side <= Side::Sell; }
bool decode(std::span<const std::byte> in, CancelAckMsg& m) {
    return get_all(in, m) && m.reason <= exchange::CancelReason::Expired;
}
bool decode(std::span<const std::byte> in, SessionRejectMsg& m) {
    return get_all(in, m) && m.reason >= SessionRejectReason::NotLoggedOn && m.reason <= SessionRejectReason::BadFrame;
}

bool known_type(MsgType t) noexcept {
    switch (t) {
        case MsgType::Hello: case MsgType::HelloAck: case MsgType::Logon: case MsgType::LogonAck:
        case MsgType::Logout: case MsgType::Heartbeat: case MsgType::ResendRequest: case MsgType::SequenceReset:
        case MsgType::NewOrder: case MsgType::Cancel: case MsgType::Modify: case MsgType::Ack: case MsgType::Reject:
        case MsgType::Fill: case MsgType::CancelAck: case MsgType::ReplaceAck: case MsgType::MarketData:
        case MsgType::SessionReject: return true;
    }
    return false;
}

bool payload_size_ok(MsgType t, std::size_t n) noexcept {
    switch (t) {
        case MsgType::Hello: return n == wire_size<HelloMsg>();
        case MsgType::HelloAck: return n == wire_size<HelloAckMsg>();
        case MsgType::Logon: return n == wire_size<LogonMsg>();
        case MsgType::LogonAck: return n == wire_size<LogonAckMsg>();
        case MsgType::Logout:
        case MsgType::Heartbeat: return n == 0;
        case MsgType::ResendRequest: return n == wire_size<ResendRequestMsg>();
        case MsgType::SequenceReset: return n == wire_size<SequenceResetMsg>();
        case MsgType::NewOrder: return n == wire_size<NewOrderMsg>();
        case MsgType::Cancel: return n == wire_size<CancelMsg>();
        case MsgType::Modify: return n == wire_size<ModifyMsg>();
        case MsgType::Ack: return n == wire_size<AckMsg>();
        case MsgType::Reject: return n == wire_size<RejectMsg>();
        case MsgType::Fill: return n == wire_size<FillMsg>();
        case MsgType::CancelAck: return n == wire_size<CancelAckMsg>();
        case MsgType::ReplaceAck: return n == wire_size<ReplaceAckMsg>();
        case MsgType::MarketData: return n >= 1 && n <= kMaxPayload;
        case MsgType::SessionReject: return n == wire_size<SessionRejectMsg>();
    }
    return false;
}

LogonMsg make_logon(OwnerId owner, const std::string& user) {
    LogonMsg m;
    m.owner = owner;
    std::copy_n(user.begin(), std::min(user.size(), kUserBytes), m.user.begin());
    return m;
}

exchange::NewOrder to_new_order(const NewOrderMsg& m, OwnerId owner) {
    exchange::NewOrder n;
    n.sym = m.sym, n.owner = owner, n.cl_id = m.cl_id, n.side = m.side, n.type = m.type, n.tif = m.tif, n.px = m.px;
    n.stop_px = m.stop_px, n.qty = m.qty, n.display_qty = m.display_qty, n.peg = m.peg, n.peg_offset = m.peg_offset;
    n.stp_group = m.stp_group, n.stp = m.stp, n.flags = m.flags;
    return n;
}

}  // namespace meridian::gateway
