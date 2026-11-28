// Session state machine on a ManualClock: logon rules, heartbeats, timeout, gaps, duplicates, resend, dedupe.
#include <qc/test.hpp>

#include "gw_gen.hpp"
#include "meridian/gateway/session.hpp"
#include "meridian/testing/prop.hpp"

using namespace gwtest;
using Action = Session::Action;

namespace {
struct Out {
    FrameHeader h;
    Bytes payload;
};
// Takes everything the session wants to send.
std::vector<Out> drain(Session& s) {
    FrameParser p;
    std::vector<Out> v;
    std::size_t off = 0;
    Bytes& b = s.out_bytes();
    while (off < b.size()) {
        off += p.feed({b.data() + off, std::min(kReadChunk, b.size() - off)});
        FrameHeader h;
        std::span<const std::byte> pl;
        for (ParseError e = p.next(h, pl); e != ParseError::NeedMore; e = p.next(h, pl)) {
            REQUIRE(e == ParseError::None);
            v.push_back({h, Bytes(pl.begin(), pl.end())});
        }
    }
    b.clear();
    return v;
}
Action feed(Session& s, MsgType t, Seq seq, const Bytes& pl) {
    return s.on_inbound({static_cast<std::uint32_t>(kMinFrame + pl.size()), t, kProtocolVersion, seq}, pl);
}
Action feed(Session& s, MsgType t, Seq seq) { return feed(s, t, seq, sample_payload(t)); }
Bytes of(const Payload& p) { return Bytes(p.view().begin(), p.view().end()); }

SessionRejectReason reject_reason(const Out& o) {
    REQUIRE(o.h.type == MsgType::SessionReject);
    SessionRejectMsg m;
    REQUIRE(decode(o.payload, m));
    return m.reason;
}

// A server session logged on as owner 7 with inbound seq 3 next and outbound drained.
struct Rig {
    core::ManualClock clock;
    SessionConfig cfg;
    Session s;
    explicit Rig(SessionConfig c = {}) : cfg(c), s(0, c, clock) {
        CHECK(feed(s, MsgType::Hello, 1) == Action::None);
        CHECK(feed(s, MsgType::Logon, 2) == Action::Deliver);
        s.accept_logon();
        const auto out = drain(s);
        REQUIRE(out.size() == 2);
        CHECK(out[0].h.type == MsgType::HelloAck);
        CHECK(out[1].h.type == MsgType::LogonAck);
        CHECK(s.owner() == 7);
        CHECK(s.user() == "alice");
    }
    Action order_at(Seq seq, ClientOrderId cl) { return feed(s, MsgType::NewOrder, seq, of(encode(order(cl)))); }
};
}  // namespace

TEST_CASE("order before logon: SessionReject then Disconnect, nothing delivered") {
    for (const MsgType t : {MsgType::NewOrder, MsgType::Cancel, MsgType::Modify, MsgType::Heartbeat, MsgType::Logout}) {
        core::ManualClock clock;
        Session s(0, {}, clock);
        CHECK(feed(s, MsgType::Hello, 1) == Action::None);
        drain(s);
        CHECK(feed(s, t, 2) == Action::Disconnect);
        const auto out = drain(s);
        REQUIRE(out.size() == 1);
        CHECK(reject_reason(out[0]) == SessionRejectReason::NotLoggedOn);
        CHECK(s.dead());
        CHECK(feed(s, MsgType::Logon, 3) == Action::Disconnect);
    }
}

TEST_CASE("bad logons: without Hello, owner 0, owner mismatch, wrong protocol") {
    core::ManualClock clock;
    Session a(0, {}, clock);
    CHECK(feed(a, MsgType::Logon, 1) == Action::Disconnect);
    Session b(0, {}, clock);
    feed(b, MsgType::Hello, 1);
    CHECK(feed(b, MsgType::Logon, 2, of(encode(make_logon(0, "x")))) == Action::Disconnect);
    Session c(5, {}, clock);
    feed(c, MsgType::Hello, 1);
    CHECK(feed(c, MsgType::Logon, 2) == Action::Disconnect);  // sample logon is owner 7
    Session d(0, {}, clock);
    CHECK(feed(d, MsgType::Hello, 1, of(encode(HelloMsg{2}))) == Action::Disconnect);
    Rig r;
    CHECK(feed(r.s, MsgType::Logon, 3) == Action::Reject);
    CHECK_FALSE(r.s.dead());
}

TEST_CASE("heartbeat exactly at heartbeat_ns, not before; any send resets the timer") {
    Rig r;
    r.clock.set(r.cfg.heartbeat_ns - 1);
    CHECK_FALSE(r.s.poll_timers());
    CHECK(drain(r.s).empty());
    r.clock.set(r.cfg.heartbeat_ns);
    CHECK_FALSE(r.s.poll_timers());
    auto out = drain(r.s);
    REQUIRE(out.size() == 1);
    CHECK(out[0].h.type == MsgType::Heartbeat);
    CHECK(out[0].h.seq == 3);
    r.clock.advance(r.cfg.heartbeat_ns / 2);
    r.s.queue_outbound(MsgType::Ack, sample_payload(MsgType::Ack));
    drain(r.s);
    r.clock.advance(r.cfg.heartbeat_ns - 1);
    r.s.poll_timers();
    CHECK(drain(r.s).empty());
    r.clock.advance(1);
    r.s.poll_timers();
    CHECK(drain(r.s).size() == 1);
}

TEST_CASE("timeout: no inbound for timeout_ns disconnects; inbound traffic defers it") {
    Rig r;
    r.clock.set(r.cfg.timeout_ns - 1);
    CHECK_FALSE(r.s.poll_timers());
    CHECK(feed(r.s, MsgType::Heartbeat, 3) == Action::None);
    r.clock.advance(r.cfg.timeout_ns - 1);
    CHECK_FALSE(r.s.poll_timers());
    r.clock.advance(1);
    CHECK(r.s.poll_timers());
    CHECK(r.s.dead());
    CHECK(feed(r.s, MsgType::Heartbeat, 4) == Action::Disconnect);
}

TEST_CASE("gap: one ResendRequest, frames held, delivered in order once the hole is filled") {
    Rig r;
    CHECK(r.order_at(5, 105) == Action::GapDetected);
    auto out = drain(r.s);
    REQUIRE(out.size() == 1);
    CHECK(out[0].h.type == MsgType::ResendRequest);
    ResendRequestMsg req;
    REQUIRE(decode(out[0].payload, req));
    CHECK(req.from == 3);
    CHECK(req.to == 0);
    CHECK(r.order_at(6, 106) == Action::GapDetected);
    CHECK(r.order_at(5, 105) == Action::Duplicate);  // already held
    CHECK(drain(r.s).empty());
    FrameHeader h;
    Bytes pl;
    Action a{};
    CHECK_FALSE(r.s.next_buffered(h, pl, a));
    CHECK(r.order_at(3, 103) == Action::Deliver);
    CHECK_FALSE(r.s.next_buffered(h, pl, a));
    CHECK(r.order_at(4, 104) == Action::Deliver);
    for (const Seq want : {Seq{5}, Seq{6}}) {
        REQUIRE(r.s.next_buffered(h, pl, a));
        CHECK(h.seq == want);
        CHECK(a == Action::Deliver);
    }
    CHECK_FALSE(r.s.next_buffered(h, pl, a));
    CHECK(r.s.next_in_seq() == 7);
}

TEST_CASE("duplicate seq is ignored") {
    Rig r;
    CHECK(r.order_at(3, 1) == Action::Deliver);
    CHECK(r.order_at(3, 2) == Action::Duplicate);
    CHECK(r.order_at(1, 3) == Action::Duplicate);
    CHECK(drain(r.s).empty());
    CHECK_FALSE(r.s.seen_cl_id(2));
}

TEST_CASE("gap buffer overflow disconnects") {
    SessionConfig cfg;
    cfg.gap_buffer = 4;
    Rig r(cfg);
    for (Seq s = 10; s < 14; ++s) CHECK(r.order_at(s, s) == Action::GapDetected);
    CHECK(r.order_at(14, 14) == Action::Disconnect);
    CHECK(reject_reason(drain(r.s).back()) == SessionRejectReason::GapOverflow);
}

TEST_CASE("duplicate cl_id gets a Reject; the set can be shared across sessions") {
    std::unordered_set<ClientOrderId> store;
    Rig r;
    r.s.set_cl_id_store(&store);
    CHECK(r.order_at(3, 50) == Action::Deliver);
    CHECK(r.order_at(4, 50) == Action::Reject);
    const auto out = drain(r.s);
    REQUIRE(out.size() == 1);
    RejectMsg m;
    REQUIRE(decode(out[0].payload, m));
    CHECK(m.cl_id == 50);
    CHECK(m.reason == kRejectDuplicateClId);
    CHECK(m.request == MsgType::NewOrder);
    Rig again;
    again.s.set_cl_id_store(&store);
    CHECK(again.order_at(3, 50) == Action::Reject);
}

TEST_CASE("unknown type, wrong direction and bad payload: SessionReject, session survives, seq consumed") {
    Rig r;
    CHECK(feed(r.s, static_cast<MsgType>(77), 3, Bytes(4)) == Action::Reject);
    CHECK(feed(r.s, MsgType::Fill, 4) == Action::Reject);
    CHECK(feed(r.s, MsgType::NewOrder, 5, Bytes(10)) == Action::Reject);
    const auto out = drain(r.s);
    REQUIRE(out.size() == 3);
    CHECK(reject_reason(out[0]) == SessionRejectReason::UnknownType);
    CHECK(reject_reason(out[1]) == SessionRejectReason::UnexpectedType);
    CHECK(reject_reason(out[2]) == SessionRejectReason::BadPayload);
    CHECK_FALSE(r.s.dead());
    CHECK(r.order_at(6, 1) == Action::Deliver);
}

TEST_CASE("P-11: outbound seqs are consecutive and a resend returns exactly the requested range") {
    struct In {
        int messages;
        Seq from, to;
    };
    const auto gen = [](qc::RngStream& r, int size) {
        In in;
        in.messages = size;
        const Seq last = static_cast<Seq>(size) + 2;
        in.from = static_cast<Seq>(r.uniform_int(1, static_cast<std::int64_t>(last)));
        in.to = r.uniform_int(0, 3) == 0 ? 0 : static_cast<Seq>(r.uniform_int(static_cast<std::int64_t>(in.from),
                                                                              static_cast<std::int64_t>(last) + 3));
        return in;
    };
    const auto prop = [](const In& in, std::string& why) {
        core::ManualClock clock;
        Session s(0, {}, clock);
        feed(s, MsgType::Hello, 1);
        feed(s, MsgType::Logon, 2);
        s.accept_logon();
        for (int i = 0; i < in.messages; ++i)
            s.queue_outbound(MsgType::Ack, of(encode(AckMsg{static_cast<ClientOrderId>(i), 1, 1, Side::Buy, 1, 1, 1})));
        const auto first = drain(s);
        for (std::size_t i = 0; i < first.size(); ++i)
            if (first[i].h.seq != i + 1) return why = "outbound seqs not consecutive", false;
        feed(s, MsgType::ResendRequest, 3, of(encode(ResendRequestMsg{in.from, in.to})));
        const auto again = drain(s);
        const Seq last = first.size();
        const Seq to = in.to == 0 ? last : std::min<Seq>(in.to, last);
        const std::size_t want = in.from > to ? 0 : static_cast<std::size_t>(to - in.from + 1);
        if (again.size() != want) return why = "resend count " + std::to_string(again.size()), false;
        for (std::size_t i = 0; i < again.size(); ++i) {
            const Out& o = first[static_cast<std::size_t>(in.from) - 1 + i];
            if (!(again[i].h == o.h) || again[i].payload != o.payload) return why = "resent frame differs", false;
        }
        s.queue_outbound(MsgType::Heartbeat, {});
        if (drain(s).at(0).h.seq != last + 1) return why = "resend consumed a seq", false;
        return true;
    };
    CHECK(meridian::testing::for_all<In>("resend", 1011, 200, 300, gen, prop,
                                         [](const In& in) { return std::to_string(in.messages); }));
}

TEST_CASE("a request older than the resend buffer disconnects") {
    SessionConfig cfg;
    cfg.resend_buffer = 8;
    Rig r(cfg);
    for (int i = 0; i < 20; ++i) r.s.queue_outbound(MsgType::Heartbeat, {});
    drain(r.s);  // outbound seqs 1..22; kept: 15..22
    CHECK(feed(r.s, MsgType::ResendRequest, 3, of(encode(ResendRequestMsg{15, 0}))) == Action::None);
    CHECK(drain(r.s).size() == 8);
    CHECK(feed(r.s, MsgType::ResendRequest, 4, of(encode(ResendRequestMsg{14, 0}))) == Action::Disconnect);
    CHECK(reject_reason(drain(r.s).back()) == SessionRejectReason::ResendUnavailable);
}

TEST_CASE("a ResendRequest ahead of a gap acts at once and is not repeated when the gap fills") {
    Rig r;
    CHECK(feed(r.s, MsgType::ResendRequest, 4, of(encode(ResendRequestMsg{1, 2}))) == Action::GapDetected);
    auto out = drain(r.s);
    REQUIRE(out.size() == 3);  // two retransmissions plus our own ResendRequest
    CHECK(out[0].h.seq == 1);
    CHECK(out[1].h.seq == 2);
    CHECK(out[2].h.type == MsgType::ResendRequest);
    CHECK(r.order_at(3, 1) == Action::Deliver);
    FrameHeader h;
    Bytes pl;
    Action a{};
    REQUIRE(r.s.next_buffered(h, pl, a));
    CHECK(a == Action::None);
    CHECK(drain(r.s).empty());
}

TEST_CASE("SequenceReset moves the expected seq forward only and drops held frames below it") {
    Rig r;
    CHECK(r.order_at(5, 1) == Action::GapDetected);
    CHECK(r.order_at(9, 2) == Action::GapDetected);
    CHECK(feed(r.s, MsgType::SequenceReset, 3, of(encode(SequenceResetMsg{9}))) == Action::None);
    FrameHeader h;
    Bytes pl;
    Action a{};
    REQUIRE(r.s.next_buffered(h, pl, a));
    CHECK(h.seq == 9);
    CHECK(r.s.next_in_seq() == 10);
    feed(r.s, MsgType::SequenceReset, 10, of(encode(SequenceResetMsg{2})));
    CHECK(r.s.next_in_seq() == 11);
}

TEST_CASE("a peer that never reads is dropped once max_out_bytes is exceeded") {
    SessionConfig cfg;
    cfg.max_out_bytes = 1000;
    Rig r(cfg);
    for (int i = 0; i < 100 && !r.s.dead(); ++i) r.s.queue_outbound(MsgType::Ack, sample_payload(MsgType::Ack));
    CHECK(r.s.dead());
    CHECK(r.s.out_bytes().size() <= 1000 + kMinFrame + kMaxPayload);
}

TEST_CASE("client role: replies are delivered, LogonAck logs on, heartbeats flow") {
    core::ManualClock clock;
    Session c(7, {}, clock, Session::Role::Client);
    CHECK(feed(c, MsgType::HelloAck, 1) == Action::Deliver);
    CHECK_FALSE(c.logged_on());
    CHECK(feed(c, MsgType::LogonAck, 2) == Action::Deliver);
    CHECK(c.logged_on());
    for (const MsgType t : {MsgType::Ack, MsgType::Reject, MsgType::Fill, MsgType::CancelAck, MsgType::ReplaceAck,
                            MsgType::MarketData, MsgType::SessionReject, MsgType::Logout})
        CHECK(feed(c, t, c.next_in_seq()) == Action::Deliver);
    CHECK(feed(c, MsgType::NewOrder, c.next_in_seq()) == Action::Reject);
    drain(c);
    clock.advance(SessionConfig{}.heartbeat_ns);
    c.poll_timers();
    CHECK(drain(c).at(0).h.type == MsgType::Heartbeat);
}
