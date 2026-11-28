// Engine -> ITCH mapping (WORKPLAN WP-08): scripted engine scenarios with the exact message list, the L3 builder's
// handling of unknown references, configuration limits, including iceberg, peg, stop and auction flow.
#include <qc/test.hpp>

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "meridian/exchange/engine.hpp"
#include "meridian/feed/l3_book.hpp"
#include "meridian/feed/publisher.hpp"

using namespace meridian;
using namespace meridian::exchange;
using meridian::feed::DecodeError;
using meridian::feed::ItchPublisher;
using meridian::feed::L3BookBuilder;
namespace fd = meridian::feed;

namespace {
// Renders each message compactly and feeds it to an L3 builder.
struct Log final : fd::Handler {
    std::vector<std::string> out;
    L3BookBuilder book;
    void feed(std::span<const std::byte> m) {
        REQUIRE(fd::decode_one(m, *this).err == DecodeError::None);
        REQUIRE(fd::decode_one(m, book).consumed == m.size());
    }
    template <class... A>
    void put(const A&... a) {
        std::ostringstream o;
        (o << ... << a);
        out.push_back(o.str());
    }
    void on_add(const fd::AddOrder& m) override { put("A ", m.ref, ' ', m.side, ' ', m.shares, '@', m.px4); }
    void on_executed(const fd::OrderExecuted& m) override { put("E ", m.ref, ' ', m.shares, " m", m.match); }
    void on_cancel(const fd::OrderCancel& m) override { put("X ", m.ref, ' ', m.shares); }
    void on_delete(const fd::OrderDelete& m) override { put("D ", m.ref); }
    void on_replace(const fd::OrderReplace& m) override { put("U ", m.orig_ref, '>', m.new_ref, ' ', m.shares, '@', m.px4); }
    void on_cross(const fd::CrossTrade& m) override { put("Q ", m.shares, '@', m.px4, ' ', m.cross_type, " m", m.match); }
    void on_noii(const fd::Noii& m) override {
        put("I ", m.paired, ' ', m.imbalance, m.direction, ' ', m.ref_px4, ' ', m.cross_type);
    }
    void on_system_event(const fd::SystemEvent& m) override { put("S ", m.event_code); }
    void on_trading_action(const fd::TradingAction& m) override { put("H ", m.trading_state); }
    void on_stock_directory(const fd::StockDirectory& m) override {
        put("R ", m.h.locate, ' ', std::string(m.stock, 8), '|');
    }
    std::vector<std::string> take() { return std::exchange(out, {}); }
};

using Strings = std::vector<std::string>;

SymbolSpec spec(SymbolId id = 1) {
    SymbolSpec s;
    s.id = id, s.name = "ABC", s.tick_px4 = 100, s.min_px = 1, s.max_px = 200, s.ref_px = 100;
    return s;
}

struct Rig {
    Engine eng{{1u << 10}};
    Log log;
    ItchPublisher pub{{spec()}, [this](std::span<const std::byte> m) { log.feed(m); }};
    Rig() { eng.add_symbol(spec()); }
    Strings run(const Command& c) {
        eng.submit(c, pub);
        pub.end_of_command();
        return log.take();
    }
};

Command limit(Side s, Qty q, Px px, Tif tif = Tif::Day, std::uint32_t group = 0, StpMode stp = StpMode::None) {
    Command c;
    c.n.sym = 1, c.n.owner = 1, c.n.side = s, c.n.qty = q, c.n.px = px, c.n.tif = tif;
    c.n.stp_group = group, c.n.stp = stp;
    return c;
}
Command cancel(OrderId id) {
    Command c;
    c.kind = Command::Kind::Cancel;
    c.c = {1, 1, id};
    return c;
}
Command modify(OrderId id, Px px, Qty q) {
    Command c;
    c.kind = Command::Kind::Modify;
    c.m = {1, 1, id, px, q};
    return c;
}
}  // namespace

TEST_CASE("rest, partial and full execution; the taker is never published; IOC / market send nothing") {
    Rig r;
    CHECK(r.run(limit(Side::Sell, 10, 101)) == Strings{"A 1 S 10@10100"});
    CHECK(r.run(limit(Side::Buy, 4, 101)) == Strings{"E 1 4 m1"});
    CHECK(r.run(limit(Side::Buy, 3, 99, Tif::Ioc)).empty());
    CHECK(r.run(limit(Side::Buy, 8, 101)) == Strings{"E 1 6 m2", "A 2 B 2@10100"});  // fill to zero: no D
    Command mkt = limit(Side::Sell, 5, 0);
    mkt.n.type = OrdType::Market, mkt.n.px = kNoPx;
    CHECK(r.run(mkt) == Strings{"E 2 2 m3"});
    CHECK(r.log.book.order_count() == 0);
    Command fok = limit(Side::Buy, 3, 101, Tif::Fok);
    CHECK(r.run(fok).empty());  // rejected
    CHECK(r.log.book.unknown_refs() == 0);
}

TEST_CASE("cancel -> D; qty down -> X; price change or qty up -> U with a new ref") {
    Rig r;
    r.run(limit(Side::Buy, 10, 99));                                  // id 1, ref 1
    CHECK(r.run(modify(1, 99, 7)) == Strings{"X 1 3"});               // keeps priority and ref
    CHECK(r.run(modify(1, 98, 7)) == Strings{"U 1>2 7@9800"});        // price change
    CHECK(r.run(modify(1, 98, 9)) == Strings{"U 2>3 9@9800"});        // quantity up
    CHECK(r.run(modify(1, 98, 9)) == Strings{"U 3>4 9@9800"});        // same price and size still loses priority
    CHECK(r.pub.ref_of(1) == 4);
    CHECK(r.run(cancel(1)) == Strings{"D 4"});
    CHECK(r.pub.ref_of(1) == 0);
    r.run(limit(Side::Buy, 5, 99));
    CHECK(r.run(modify(2, 99, 0)) == Strings{"D 5"});  // modify to nothing is a cancel
    CHECK(r.run(cancel(2)).empty());                   // rejected: unknown order
}

TEST_CASE("a modify that crosses: fully filled -> D, partly filled -> U with the remainder") {
    Rig r;
    r.run(limit(Side::Sell, 5, 101));  // id 1, ref 1
    r.run(limit(Side::Buy, 5, 99));    // id 2, ref 2
    CHECK(r.run(modify(2, 101, 5)) == Strings{"E 1 5 m1", "D 2"});
    r.run(limit(Side::Sell, 3, 101));  // id 3, ref 3
    r.run(limit(Side::Buy, 4, 99));    // id 4, ref 4
    CHECK(r.run(modify(4, 102, 8)) == Strings{"E 3 3 m2", "U 4>5 5@10200"});
    CHECK(r.log.book.best_bid(2) == 10200);
    CHECK(r.log.book.best_ask(2) == kNoPx);
}

TEST_CASE("STP: decrement -> X on the maker, cancel-oldest -> D, aggressor effects are silent") {
    Rig r;
    r.run(limit(Side::Sell, 10, 101, Tif::Day, 7));  // id 1
    CHECK(r.run(limit(Side::Buy, 4, 101, Tif::Day, 7, StpMode::Decrement)) == Strings{"X 1 4"});
    CHECK(r.run(limit(Side::Buy, 2, 101, Tif::Day, 7, StpMode::CancelNewest)).empty());
    CHECK(r.run(limit(Side::Buy, 3, 101, Tif::Day, 7, StpMode::CancelOldest)) == Strings{"D 1", "A 2 B 3@10100"});
    CHECK(r.run(limit(Side::Sell, 9, 101, Tif::Day, 7, StpMode::CancelBoth)) == Strings{"D 2"});
    CHECK(r.log.book.order_count() == 0);
}

TEST_CASE("start of day, phase change and end of day") {
    Rig r;
    r.pub.start_of_day(5);
    CHECK(r.log.take() == Strings{"S O", "R 2 ABC     |", "S S", "S Q"});
    Command ph;
    ph.kind = Command::Kind::Phase;
    ph.p = {1, Phase::Continuous};
    CHECK(r.run(ph) == Strings{"H T"});
    r.pub.end_of_day(9);
    CHECK(r.log.take() == Strings{"S M", "S E", "S C"});
}

TEST_CASE("symbols that ITCH cannot represent are rejected at configuration") {
    const auto out = [](std::span<const std::byte>) {};
    const auto make = [&](SymbolSpec s) { ItchPublisher p({s}, out); };
    SymbolSpec s = spec();
    s.max_px = 429'496, s.min_px = 1, s.tick_px4 = 10'000;  // 4'294'960'000 fits in u32
    CHECK_NOTHROW(make(s));
    s.max_px = 429'497;
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    s = spec(), s.tick_px4 = 0;
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    s = spec(), s.name = "NINECHARS";
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    s = spec(), s.min_px = -1;
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    s = spec(), s.max_order_qty = Qty{1} << 32;
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    s = spec(0xFFFF);
    CHECK_THROWS_AS(make(s), std::invalid_argument);
    CHECK_THROWS_AS(ItchPublisher({spec(), spec()}, out), std::invalid_argument);
}

TEST_CASE("unknown refs: E / C / X / D / U are counted and the book is unchanged") {
    L3BookBuilder b;
    fd::AddOrder a;
    a.h.locate = 2, a.ref = 10, a.side = 'S', a.shares = 5, a.px4 = 100;
    b.on_add(a);
    const std::uint64_t h = b.state_hash();
    b.on_executed(fd::OrderExecuted{.ref = 11, .shares = 1});
    b.on_executed_price(fd::OrderExecutedPrice{.ref = 11, .shares = 1});
    b.on_cancel(fd::OrderCancel{.ref = 11, .shares = 1});
    b.on_delete(fd::OrderDelete{.ref = 11});
    b.on_replace(fd::OrderReplace{.orig_ref = 11, .new_ref = 12, .shares = 1, .px4 = 1});
    CHECK(b.unknown_refs() == 5);
    CHECK(b.state_hash() == h);
    CHECK(b.order_count() == 1);
    // Anomalies never corrupt the book either.
    b.on_add(a);                                                                          // duplicate live ref
    b.on_replace(fd::OrderReplace{.orig_ref = 10, .new_ref = 10, .shares = 0, .px4 = 1});  // zero shares
    CHECK(b.anomalies() == 2);
    CHECK(b.state_hash() == h);
    b.on_cancel(fd::OrderCancel{.ref = 10, .shares = 99});  // more than resting: clamped, removed
    CHECK(b.anomalies() == 3);
    CHECK(b.order_count() == 0);
    CHECK(b.check().empty());
}

namespace {
Command order(Side side, Qty q, Px px, OrdType type, Tif tif = Tif::Day) {
    Command c = limit(side, q, px, tif);
    c.n.type = type;
    if (type == OrdType::Market || type == OrdType::Stop || type == OrdType::Peg) c.n.px = kNoPx;
    return c;
}
Command phase(Phase p) {
    Command c;
    c.kind = Command::Kind::Phase;
    c.p = {1, p};
    return c;
}
}  // namespace

TEST_CASE("iceberg: only the slice is published, a refill is a new A with no D, shrinking the reserve is silent") {
    Rig r;
    Command ice = limit(Side::Sell, 25, 101);
    ice.n.display_qty = 10;
    CHECK(r.run(ice) == Strings{"A 1 S 10@10100"});
    r.run(limit(Side::Sell, 5, 101));  // id 2, ref 2: behind the first slice
    CHECK(r.run(limit(Side::Buy, 12, 101)) == Strings{"E 1 10 m1", "A 3 S 10@10100", "E 2 2 m2"});
    CHECK(r.log.book.queue_ahead(3) == 3);  // the new slice queues behind what is left of order 2
    CHECK(r.run(modify(1, 101, 11)).empty());  // total 15 -> 11: taken from the 5 in reserve
    CHECK(r.run(modify(1, 101, 4)) == Strings{"X 3 6"});
    CHECK(r.run(cancel(1)) == Strings{"D 3"});
}

TEST_CASE("peg: published at its price, repriced with U, parked with D, back with A") {
    Rig r;
    r.run(limit(Side::Buy, 5, 99));  // id 1, ref 1
    Command peg = order(Side::Buy, 3, kNoPx, OrdType::Peg);
    peg.n.peg = PegRef::Primary;
    CHECK(r.run(peg) == Strings{"A 2 B 3@9900"});
    CHECK(r.run(limit(Side::Buy, 4, 100)) == Strings{"A 3 B 4@10000", "U 2>4 3@10000"});
    CHECK(r.run(cancel(3)) == Strings{"D 3", "U 4>5 3@9900"});
    CHECK(r.run(cancel(1)) == Strings{"D 1", "D 5"});     // no reference left: parked
    CHECK(r.run(limit(Side::Buy, 1, 97)) == Strings{"A 6 B 1@9700", "A 7 B 3@9700"});
    CHECK(r.log.book.unknown_refs() == 0);
}

TEST_CASE("stops: nothing until triggered; a triggered stop-limit rests with A, a triggered market stop is silent") {
    Rig r;
    r.run(limit(Side::Sell, 2, 100));  // id 1
    r.run(limit(Side::Sell, 2, 101));  // id 2
    Command sl = order(Side::Buy, 4, 100, OrdType::StopLimit);
    sl.n.stop_px = 100;
    CHECK(r.run(sl).empty());
    Command st = order(Side::Buy, 1, kNoPx, OrdType::Stop);
    st.n.stop_px = 100;
    CHECK(r.run(st).empty());
    // The trade at 100 fires both: the stop-limit (bid 100, nothing left to cross) rests, then the stop buys at 101.
    CHECK(r.run(limit(Side::Buy, 2, 100)) == Strings{"E 1 2 m1", "A 3 B 4@10000", "E 2 1 m2"});
    CHECK(r.log.book.order_count() == 2);
}

TEST_CASE("auction: H and I while collecting, E for each displayed side, one Q, residual keeps its ref") {
    Rig r;
    CHECK(r.run(phase(Phase::PreOpen)) == Strings{"H Q"});
    CHECK(r.run(limit(Side::Buy, 10, 102)) == Strings{"A 1 B 10@10200", "I 0 0N 0 O"});
    const Strings crossed = r.run(limit(Side::Sell, 4, 99));
    REQUIRE(crossed.size() == 2);
    CHECK(crossed[0] == "A 2 S 4@9900");
    CHECK(crossed[1].rfind("I 4 6B ", 0) == 0);
    r.run(limit(Side::Sell, 3, 100));
    CHECK(r.log.book.crossed(2));
    const Strings open = r.run(phase(Phase::Continuous));
    // Candidates 100 and 102 pair 7 with 3 left over, buy pressure: the highest, 102, wins.
    CHECK(open == Strings{"E 2 4 m1", "E 1 4 m1", "E 3 3 m2", "E 1 3 m2", "Q 7@10200 O m1", "H T"});  // sell side first
    CHECK(r.log.book.order_count() == 1);
    CHECK(r.log.book.shares(1) == 3);
    CHECK_FALSE(r.log.book.crossed(2));
}

TEST_CASE("auction: a market order is never displayed; AtClose remainders are deleted at the close") {
    Rig r;
    r.run(phase(Phase::ClosingAuction));
    Command mkt = order(Side::Buy, 5, kNoPx, OrdType::Market, Tif::AtClose);
    CHECK(r.run(mkt).size() <= 1);  // at most an I
    CHECK(r.log.book.order_count() == 0);
    Command ask = limit(Side::Sell, 8, 100, Tif::AtClose);
    r.run(ask);
    const Strings close = r.run(phase(Phase::Closed));
    CHECK(close == Strings{"E 1 5 m1", "Q 5@10000 C m1", "D 1", "H H"});
    CHECK(r.log.book.order_count() == 0);
    CHECK(r.log.book.unknown_refs() == 0);
    CHECK(r.log.book.anomalies() == 0);
}
