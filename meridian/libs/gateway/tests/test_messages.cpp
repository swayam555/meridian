// Payload codecs: round trip, exact size, enum range checks, symbol record codec.
#include <qc/test.hpp>

#include "gw_gen.hpp"
#include "meridian/gateway/sequencer.hpp"

using namespace gwtest;

namespace {
template <class M>
void round_trip(const M& m, MsgType type) {
    const Payload p = encode(m);
    CHECK(payload_size_ok(type, p.size));
    CHECK_FALSE(payload_size_ok(type, p.size + 1u));
    M back{};
    REQUIRE(decode(p.view(), back));
    CHECK(encode(back).data == p.data);
    for (std::size_t n = 0; n < p.size; ++n) CHECK_FALSE(decode(p.view().first(n), back));
    Bytes longer(p.view().begin(), p.view().end());
    longer.push_back(std::byte{0});
    CHECK_FALSE(decode(longer, back));
}
}  // namespace

TEST_CASE("every payload round trips and rejects a wrong size") {
    round_trip(HelloMsg{}, MsgType::Hello);
    round_trip(HelloAckMsg{5, 6}, MsgType::HelloAck);
    round_trip(make_logon(0xDEADBEEF, "a-very-long-user-name-indeed"), MsgType::Logon);
    round_trip(LogonAckMsg{3, 99}, MsgType::LogonAck);
    round_trip(ResendRequestMsg{1, 0}, MsgType::ResendRequest);
    round_trip(SequenceResetMsg{~0ULL}, MsgType::SequenceReset);
    round_trip(CancelMsg{1, 2, 3}, MsgType::Cancel);
    round_trip(ModifyMsg{1, 2, -3, -4, 65535}, MsgType::Modify);
    round_trip(AckMsg{1, 2, 3, Side::Sell, kNoPx, 5, 6}, MsgType::Ack);
    round_trip(RejectMsg{1, 2, MsgType::Modify, kRejectDuplicateClId}, MsgType::Reject);
    round_trip(FillMsg{1, 2, 3, Side::Buy, 4, 5, kFillAuction}, MsgType::Fill);
    round_trip(CancelAckMsg{1, 2, 3, 4, exchange::CancelReason::Expired}, MsgType::CancelAck);
    round_trip(ReplaceAckMsg{1, 2, 3, 4, 5}, MsgType::ReplaceAck);
    round_trip(SessionRejectMsg{SessionRejectReason::BadFrame, 8}, MsgType::SessionReject);
    CHECK(make_logon(1, "0123456789abcdefXYZ").user[15] == 'f');
}

TEST_CASE("NewOrder keeps every field, including negative values, and maps to the engine command") {
    NewOrderMsg m = order(0x1122334455667788ULL, Side::Sell, -5, -6, 65535);
    m.type = exchange::OrdType::Peg, m.tif = exchange::Tif::AtClose, m.stop_px = kNoPx, m.display_qty = 7;
    m.peg = exchange::PegRef::Mid, m.peg_offset = -2, m.stp = exchange::StpMode::Decrement, m.flags = 0xABCD;
    m.stp_group = 0x01020304;
    NewOrderMsg back;
    REQUIRE(decode(encode(m).view(), back));
    CHECK(back == m);
    round_trip(m, MsgType::NewOrder);
    const exchange::NewOrder n = to_new_order(m, 9);
    CHECK(n.owner == 9);
    CHECK(n.cl_id == m.cl_id);
    CHECK(n.stp_group == m.stp_group);
    CHECK(n.peg_offset == -2);
    CHECK(n.flags == 0xABCD);
}

TEST_CASE("out-of-range enums do not decode") {
    const Payload good = encode(order(1));
    NewOrderMsg out;
    // offsets: cl_id 0, sym 8, side 10, type 11, tif 12, ... peg 45, offset 46, stp 54
    for (const auto& [at, value] : {std::pair{10, 2}, {11, 5}, {12, 6}, {45, 4}, {54, 5}}) {
        Payload p = good;
        p.data[static_cast<std::size_t>(at)] = static_cast<std::byte>(value);
        CHECK_FALSE(decode(p.view(), out));
    }
    CancelAckMsg c;
    Payload p = encode(CancelAckMsg{});
    p.data[p.size - 1u] = std::byte{7};
    CHECK_FALSE(decode(p.view(), c));
    SessionRejectMsg s;
    p = encode(SessionRejectMsg{});
    p.data[0] = std::byte{0};
    CHECK_FALSE(decode(p.view(), s));
}

TEST_CASE("symbol records round trip and every other size is refused") {
    exchange::SymbolSpec s;
    s.id = 7, s.name = "ABCDEFGH", s.tick_px4 = 100, s.min_px = -5, s.max_px = 500, s.ref_px = 3, s.lot = 10;
    s.max_order_qty = 12345, s.max_sweep_levels = 4, s.max_stop_cascade = 9;
    const Bytes b = encode_symbol(s);
    const auto back = decode_symbol(b);
    REQUIRE(back.has_value());
    CHECK(encode_symbol(*back) == b);
    CHECK(back->name == s.name);
    CHECK(back->min_px == -5);
    CHECK(back->max_stop_cascade == 9);
    for (std::size_t n = 0; n < b.size(); ++n) CHECK_FALSE(decode_symbol({b.data(), n}).has_value());
}
