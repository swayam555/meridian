// Real sockets on 127.0.0.1, ephemeral ports: a 4-client crowd checked against the journal, then protocol behaviour.
#include <qc/test.hpp>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "../apps/crowd.hpp"
#include "gw_gen.hpp"
#include "meridian/gateway/server.hpp"

using namespace gwtest;
using namespace std::chrono_literals;

namespace {
SessionConfig patient() {  // sanitizer builds are slow: no timeouts by accident
    SessionConfig c;
    c.timeout_ns = 60'000'000'000;
    return c;
}
ServerConfig config(const std::string& journal) {
    ServerConfig cfg;
    cfg.journal_dir = journal;
    cfg.symbols = crowd::symbols(2);
    cfg.session = patient();
    cfg.max_orders = 1u << 16;
    cfg.journal_segment_bytes = 4 << 20;
    return cfg;
}

// A bare TCP connection for hand-made bytes.
struct Raw {
    int fd = -1;
    FrameParser parser;
    std::vector<std::pair<FrameHeader, Bytes>> got;
    explicit Raw(std::uint16_t port) {
        fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        ::inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        REQUIRE(::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0);
        const timeval tv{20, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
    ~Raw() { ::close(fd); }
    void send(const Bytes& b) { CHECK(::send(fd, b.data(), b.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(b.size())); }
    // Reads until `n` frames have arrived in total or the server closes. Returns false if it closed.
    bool read_until(std::size_t n) {
        std::array<std::byte, 4096> rx;
        while (got.size() < n) {
            const ssize_t k = ::recv(fd, rx.data(), rx.size(), 0);
            if (k <= 0) return false;
            parser.feed({rx.data(), static_cast<std::size_t>(k)});
            FrameHeader h;
            std::span<const std::byte> pl;
            while (parser.next(h, pl) == ParseError::None) got.emplace_back(h, Bytes(pl.begin(), pl.end()));
        }
        return true;
    }
    bool closed_by_server() { return !read_until(got.size() + 1000); }
    void logon(OwnerId owner) {
        send(frame(MsgType::Hello, 1));
        const Payload who = encode(make_logon(owner, "raw"));
        send(frame(MsgType::Logon, 2, Bytes(who.view().begin(), who.view().end())));
        REQUIRE(read_until(got.size() + 2));
        REQUIRE(got.back().first.type == MsgType::LogonAck);
    }
    SessionRejectReason last_reject() {
        for (auto it = got.rbegin(); it != got.rend(); ++it) {
            SessionRejectMsg m;
            if (it->first.type == MsgType::SessionReject && decode(it->second, m)) return m.reason;
        }
        FAIL("no SessionReject received");
        return {};
    }
};
}  // namespace

TEST_CASE("loopback: 4 clients x 5000 orders, one reply each, consistent fills, replay equals the live hash") {
    const crowd::ScratchDir dir("loop");
    Server server(config(dir.path));
    crowd::CrowdConfig cc;
    cc.port = server.start();
    REQUIRE(cc.port != 0);
    cc.clients = 4;
    cc.orders = 5000;
    cc.session = patient();
    const auto ledgers = crowd::run_crowd(cc);
    server.stop();
    CHECK_FALSE(server.failed());

    const auto view = crowd::replay_journal(dir.path);
    std::uint64_t acks = 0, rejects = 0, requests = 0;
    Qty buy = 0, sell = 0;
    for (const auto& l : ledgers) {
        CAPTURE(l.owner);
        CHECK(l.connected);
        CHECK(l.finished);
        CHECK(l.sent == 5000);
        CHECK(l.missing == 0);  // exactly one Ack or Reject per order
        CHECK(l.bad_replies == 0);
        CHECK(l.acks + l.rejects == 5000);
        CHECK(l.responses == l.requests);
        CHECK(l.session_rejects == 0);
        CHECK(l.market_data > 0);
        const auto it = view.trades.find(l.owner);
        REQUIRE(it != view.trades.end());
        CHECK(l.trades == it->second);  // nothing lost, duplicated or altered
        acks += l.acks, rejects += l.rejects, requests += l.requests;
        buy += l.trades.buy, sell += l.trades.sell;
    }
    CHECK(buy == sell);
    CHECK(buy > 0);
    CHECK(rejects > 0);
    CHECK(view.new_accepted == acks);
    CHECK(view.new_rejected >= rejects);  // plus rejected cancels / modifies of unknown orders with id 0
    CHECK(view.commands == acks + rejects + requests);
    CHECK(server.commands() == view.commands);
    CHECK(view.hash == server.engine_state_hash());
    CHECK(crowd::replay_journal(dir.path).hash == view.hash);
    const auto st = server.stats();
    CHECK(st.bad_frames == 0);
    CHECK(st.disconnects == 4);
    CHECK(st.frames_in >= view.commands + 4 * 3);
}

TEST_CASE("protocol behaviour over TCP") {
    const crowd::ScratchDir dir("proto");
    ServerConfig cfg = config(dir.path);
    cfg.max_clients = 8;
    Server server(cfg);
    const std::uint16_t port = server.start();

    SUBCASE("order before logon: SessionReject and disconnect, nothing reaches the engine") {
        Raw r(port);
        r.send(frame(MsgType::NewOrder, 1));
        REQUIRE(r.read_until(1));
        CHECK(r.last_reject() == SessionRejectReason::NotLoggedOn);
        CHECK(r.closed_by_server());
        server.stop();
        CHECK(server.commands() == 0);
    }
    SUBCASE("corrupt bytes: SessionReject and disconnect") {
        Raw r(port);
        r.logon(3);
        Bytes bad = frame(MsgType::NewOrder, 3);
        bad[20] ^= std::byte{1};
        r.send(bad);
        CHECK(r.closed_by_server());
        CHECK(r.last_reject() == SessionRejectReason::BadFrame);
        Raw s(port);
        s.send(Bytes(8, std::byte{0}));
        CHECK(s.closed_by_server());
        server.stop();
        CHECK(server.stats().bad_frames == 2);
    }
    SUBCASE("unknown type: SessionReject, session survives; duplicate cl_id: Reject, also after reconnect") {
        {
            Raw r(port);
            r.logon(4);
            r.send(frame(static_cast<MsgType>(500), 3, Bytes(2)));
            r.send(frame(MsgType::NewOrder, 4));
            REQUIRE(r.read_until(4));
            CHECK(r.last_reject() == SessionRejectReason::UnknownType);
            CHECK(r.got[3].first.type == MsgType::Ack);
            r.send(frame(MsgType::NewOrder, 5));  // same cl_id 42
            std::size_t n = r.got.size();
            bool seen = false;
            while (!seen && r.read_until(++n)) {
                RejectMsg m;
                seen = r.got.back().first.type == MsgType::Reject && decode(r.got.back().second, m) &&
                       m.reason == kRejectDuplicateClId;
            }
            CHECK(seen);
            r.send(frame(MsgType::Logout, 6));
            CHECK(r.closed_by_server());
        }
        Client c("127.0.0.1", port, 4, "again", patient());
        REQUIRE(c.connect_and_logon(10s));
        REQUIRE(c.send_new(order(42)));
        std::uint16_t reason = 0;
        for (int i = 0; i < 200 && reason == 0; ++i)
            c.poll(50ms, [&](MsgType t, std::span<const std::byte> p) {
                RejectMsg m;
                if (t == MsgType::Reject && decode(p, m)) reason = m.reason;
            });
        CHECK(reason == kRejectDuplicateClId);
    }
    SUBCASE("a second logon for an active owner is refused; client cancel and modify find the symbol themselves") {
        Client a("127.0.0.1", port, 9, "a", patient()), b("localhost", port, 9, "b", patient());
        REQUIRE(a.connect_and_logon(10s));
        CHECK_FALSE(b.connect_and_logon(10s));
        REQUIRE(a.send_new(order(1, Side::Buy, 90, 5, 2)));
        OrderId id = 0;
        auto until = [&](auto pred) {
            bool done = false;
            for (int i = 0; i < 200 && !done; ++i)
                a.poll(50ms, [&](MsgType t, std::span<const std::byte> p) { done = done || pred(t, p); });
            return done;
        };
        REQUIRE(until([&](MsgType t, std::span<const std::byte> p) {
            AckMsg m;
            if (t != MsgType::Ack || !decode(p, m)) return false;
            id = m.order_id;
            return true;
        }));
        REQUIRE(a.send_modify(id, 91, 4));
        CHECK(until([&](MsgType t, std::span<const std::byte> p) {
            ReplaceAckMsg m;
            return t == MsgType::ReplaceAck && decode(p, m) && m.px == 91 && m.qty == 4;
        }));
        REQUIRE(a.send_cancel(7, id));
        CHECK(until([&](MsgType t, std::span<const std::byte> p) {
            CancelAckMsg m;
            return t == MsgType::CancelAck && decode(p, m) && m.order_id == id && m.leaves == 0;
        }));
        REQUIRE(a.send_cancel(8, id, SymbolId{2}));
        CHECK(until([&](MsgType t, std::span<const std::byte> p) {
            RejectMsg m;
            return t == MsgType::Reject && decode(p, m) && m.request == MsgType::Cancel && m.cl_id == 8 &&
                   m.reason == static_cast<std::uint16_t>(exchange::Reject::UnknownOrder);
        }));
        REQUIRE(a.send_logout());
        CHECK(until([](MsgType t, std::span<const std::byte>) { return t == MsgType::Logout; }));
        CHECK(b.connect_and_logon(10s));  // the owner id is free again
    }
}

TEST_CASE("an idle connection times out and heartbeats keep an active one alive") {
    ServerConfig cfg = config("");
    cfg.session.heartbeat_ns = 50'000'000;
    cfg.session.timeout_ns = 600'000'000;
    Server server(cfg);
    const std::uint16_t port = server.start();
    SessionConfig cc = cfg.session;
    cc.timeout_ns = 60'000'000'000;
    Client busy("127.0.0.1", port, 1, "busy", cc);
    REQUIRE(busy.connect_and_logon(10s));
    Raw idle(port);
    idle.logon(2);
    for (int i = 0; i < 30; ++i) {
        busy.poll(50ms, {});
        std::this_thread::sleep_for(30ms);
    }
    CHECK(busy.connected());
    CHECK(idle.closed_by_server());
    std::size_t heartbeats = 0;
    for (const auto& [h, p] : idle.got) heartbeats += h.type == MsgType::Heartbeat;
    CHECK(heartbeats >= 2);
    server.stop();
    CHECK(server.stats().disconnects == 2);
}

TEST_CASE("configuration is validated: loopback only, empty journal, one start") {
    ServerConfig pub = config("");
    pub.bind = "0.0.0.0";
    CHECK_THROWS_AS(Server(pub).start(), std::invalid_argument);
    pub.bind = "10.0.0.1";
    CHECK_THROWS_AS(Server(pub).start(), std::invalid_argument);
    pub.bind = "not an address";
    CHECK_THROWS_AS(Server(pub).start(), std::invalid_argument);
    ServerConfig ring = config("");
    ring.ring_capacity = 1000;
    CHECK_THROWS_AS(Server(ring).start(), std::invalid_argument);

    const crowd::ScratchDir dir("reuse");
    {
        Server first(config(dir.path));
        first.start();
        CHECK_THROWS_AS(first.start(), std::invalid_argument);
        CHECK_THROWS_AS(Server(config(dir.path)).start(), std::runtime_error);  // journal locked
        first.run_for(10ms);
        first.stop();
        first.stop();
    }
    CHECK_THROWS_AS(Server(config(dir.path)).start(), std::invalid_argument);  // holds records
}

TEST_CASE("tiny rings: back-pressure in both directions neither deadlocks nor loses replies") {
    ServerConfig cfg = config("");
    cfg.ring_capacity = 4;
    Server server(cfg);
    crowd::CrowdConfig cc;
    cc.port = server.start();
    cc.clients = 3;
    cc.orders = 500;
    cc.session = patient();
    for (const auto& l : crowd::run_crowd(cc)) {
        CHECK(l.finished);
        CHECK(l.missing == 0);
        CHECK(l.bad_replies == 0);
    }
    server.stop();
    CHECK_FALSE(server.failed());
}

TEST_CASE("stop with clients mid-flight: the journal still replays to the live hash") {
    const crowd::ScratchDir dir("midstop");
    Server server(config(dir.path));
    crowd::CrowdConfig cc;
    cc.port = server.start();
    cc.clients = 3;
    cc.orders = 1'000'000;
    cc.session = patient();
    cc.stall = 5s;
    std::thread crowd_thread([&] { crowd::run_crowd(cc); });
    server.run_for(300ms);
    server.stop();
    crowd_thread.join();
    CHECK(server.commands() > 0);
    CHECK(crowd::replay_journal(dir.path).hash == server.engine_state_hash());
}
