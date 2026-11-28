// Multi-symbol behaviour: independence, global ids, symbol validation, pool exhaustion, add_symbol checks.
#include <stdexcept>

#include "scenario_util.hpp"

using namespace scn;

namespace {
SymbolSpec lot_spec() {
    SymbolSpec s = spec(2);
    s.lot = 10;
    s.max_order_qty = 100;
    return s;
}
}  // namespace

TEST_CASE("symbols are independent: the same price never matches across symbols") {
    Rig r({spec(1), spec(2), spec(3)});
    r.step("B 5@100 o1 s1", {"A#1 B 5@100 o1"});
    r.step("S 5@100 o2 s2", {"A#2 S 5@100 o2"});
    r.step("S 5@100 o3 s3", {"A#3 S 5@100 o3"});
    r.book("5@100", "-", 1);
    r.book("-", "5@100", 2);
    r.book("-", "5@100", 3);
    r.step("S 5@100 o4 s1", {"A#4 S 5@100 o4", "T 4>1 5@100 m t"});
    CHECK(r.eng.book(1).last_trade_px() == 100);
    CHECK(r.eng.book(2).last_trade_px() == kNoPx);
}

TEST_CASE("order ids are global across symbols, cancel needs the right symbol") {
    Rig r({spec(1), spec(2)});
    OrderId a = 0, b = 0;
    r.run("B 5@100 o1 s1", &a);
    r.run("B 5@100 o1 s2", &b);
    CHECK(a == 1);
    CHECK(b == 2);
    r.step("X o1 #2 s1", {"R:UnknownOrder#2"});
    r.step("X o1 #2 s2", {"C#2 5 User"});
    r.book("5@100", "-", 1);
    r.book("-", "-", 2);
}

TEST_CASE("unknown symbol is rejected for every command kind; its book view is empty") {
    Rig r;
    r.step("B 5@100 o1 s9", {"R:UnknownSymbol"});
    r.step("X o1 #1 s9", {"R:UnknownSymbol#1"});
    r.step("PH 3 s9", {"R:UnknownSymbol"});
    const BookView v = r.eng.book(9);
    CHECK(v.best_bid() == kNoPx);
    CHECK(v.best_ask() == kNoPx);
    CHECK(v.bid_qty_at(100) == 0);
    Level lv[4];
    CHECK(v.depth(Side::Buy, lv) == 0);
    CHECK(v.queue_ahead(1) == -1);
}

TEST_CASE("per-symbol lot size and max order quantity") {
    Rig r({spec(1), lot_spec()});
    r.step("B 15@100 o1 s2", {"R:BadQty"});
    r.step("B 20@100 o1 s2", {"A#1 B 20@100 o1"});
    r.step("B 110@100 o1 s2", {"R:BadQty"});
    r.step("B 100@100 o1 s2", {"A#2 B 100@100 o1"});
    r.step("M o1 #1 25@100 s2", {"R:BadQty#1"});
    r.step("B 15@100 o1 s1", {"A#3 B 15@100 o1"});  // lot 1 symbol is unaffected
}

TEST_CASE("per-symbol price ranges") {
    Rig r({spec(1, 1, 200), spec(3, 5000, 5100)});
    r.step("B 5@5050 o1 s3", {"A#1 B 5@5050 o1"});
    r.step("B 5@100 o1 s3", {"R:PxOutOfRange"});
    r.step("B 5@5050 o1 s1", {"R:PxOutOfRange"});
    r.book("5@5050", "-", 3);
}

TEST_CASE("symbol ids may be sparse; registration order does not change state hash or events") {
    auto run = [](std::initializer_list<int> order) {
        Engine e({1u << 10});
        for (const int id : order) e.add_symbol(spec(static_cast<SymbolId>(id)));
        VectorSink s;
        for (const char* c : {"B 5@100 o1 s2", "S 5@100 o2 s9", "S 4@100 o3 s2", "B 5@99 o1 s5", "S 5@99 o2 s5"})
            e.submit(parse(c, 1), s);
        std::vector<std::string> ev;
        for (const auto& x : s.events) ev.push_back(fmt(x));
        return std::pair{e.state_hash(), join(ev)};
    };
    const auto a = run({5, 2, 9});
    const auto b = run({2, 9, 5});
    const auto c = run({9, 5, 2});
    CHECK(a == b);
    CHECK(a == c);
}

TEST_CASE("add_symbol validation") {
    Engine e({1u << 10});
    e.add_symbol(spec(1));
    CHECK_THROWS_AS(e.add_symbol(spec(1)), std::invalid_argument);  // duplicate id
    CHECK_THROWS_AS(e.add_symbol(spec(2, 10, 5)), std::invalid_argument);  // min > max
    SymbolSpec bad = spec(2);
    bad.lot = 0;
    CHECK_THROWS_AS(e.add_symbol(bad), std::invalid_argument);
    CHECK_THROWS_AS(e.add_symbol(spec(2, 0, 1 << 20)), std::invalid_argument);  // 2^20 + 1 ticks: not dense-able
    e.add_symbol(spec(3, 0, (1 << 20) - 1));  // exactly 2^20 ticks (max - min = 2^20 - 1) is the largest allowed
    VectorSink s;
    e.submit(parse("B 5@1048575 o1 s3", 1), s);
    e.submit(parse("S 5@0 o2 s3", 2), s);
    REQUIRE(s.events.size() == 3);
    CHECK(s.events[2].trade.px == 1048575);
}

TEST_CASE("pool exhaustion rejects resting orders only; freeing a slot restores service") {
    Rig r({spec(1)}, EngineConfig{3});
    r.run("B 1@90 o1");
    r.run("B 1@91 o1");
    r.run("B 1@92 o1");
    r.step("B 1@93 o1", {"R:PoolExhausted"});
    r.step("S 1@92 o2", {"R:PoolExhausted"});  // conservative: a Day limit is refused even if it would fill
    r.step("S 1@92 o2 ioc", {"A#4 S 1@92 o2", "T 4>3 1@92 m t"});  // IOC never rests: allowed
    r.step("B 1@93 o1", {"A#5 B 1@93 o1"});
    r.step("BM 1 o1", {"A#6 B 1@mkt o1", "C#6 1 MarketNoLiquidity"});
}

TEST_CASE("order(): resting info and unknown ids") {
    Rig r;
    r.run("B 5@100 o7");
    const auto o = r.eng.order(1);
    REQUIRE(o.has_value());
    CHECK(o->owner == 7);
    CHECK(o->side == Side::Buy);
    CHECK(o->px == 100);
    CHECK(o->leaves == 5);
    CHECK(o->display == 5);
    CHECK(o->hidden == 0);
    CHECK(o->resting);
    CHECK(!r.eng.order(2).has_value());
    CHECK(r.eng.order(1) == r.ref.order(1));
}

TEST_CASE("queue_ahead sums the leaves of earlier orders at the same level") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 3@100 o2");
    r.run("B 4@100 o3");
    r.run("B 9@99 o4");
    const BookView v = r.eng.book(1);
    CHECK(v.queue_ahead(1) == 0);
    CHECK(v.queue_ahead(2) == 5);
    CHECK(v.queue_ahead(3) == 8);
    CHECK(v.queue_ahead(4) == 0);
    CHECK(v.queue_ahead(77) == -1);
    r.run("S 6@100 o5");  // consumes order 1 and 1 lot of order 2
    CHECK(r.eng.book(1).queue_ahead(2) == 0);
    CHECK(r.eng.book(1).queue_ahead(3) == 2);
    CHECK(r.ref.book(1).queue_ahead(3) == 2);
    r.run("M o2 #2 1@100");  // shrink in place keeps the place
    CHECK(r.eng.book(1).queue_ahead(3) == 1);
}
