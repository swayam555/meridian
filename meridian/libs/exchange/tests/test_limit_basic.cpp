// Hand scenarios: resting, fills, sweeps, FIFO, validation of limit orders. Every scenario also runs on the
// ReferenceEngine and the two must agree (Rig).
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("rest: a non-crossing limit rests and shows in depth") {
    Rig r;
    r.step("B 10@100 o1", {"A#1 B 10@100 o1"});
    r.step("S 7@101 o2", {"A#2 S 7@101 o2"});
    r.book("10@100", "7@101");
    CHECK(r.eng.book(1).best_bid() == 100);
    CHECK(r.eng.book(1).best_ask() == 101);
    CHECK(r.eng.book(1).bid_qty_at(100) == 10);
    CHECK(r.eng.book(1).ask_qty_at(101) == 7);
    CHECK(r.eng.book(1).bid_qty_at(99) == 0);
}

TEST_CASE("full fill: exact quantity empties both orders") {
    Rig r;
    r.step("B 10@100 o1", {"A#1 B 10@100 o1"});
    r.step("S 10@100 o2", {"A#2 S 10@100 o2", "T 2>1 10@100 m t"});
    r.book("-", "-");
    CHECK(r.eng.book(1).last_trade_px() == 100);
    CHECK(!r.eng.order(1).has_value());
}

TEST_CASE("partial fill: taker larger than maker rests its remainder") {
    Rig r;
    r.step("B 10@100 o1", {"A#1 B 10@100 o1"});
    r.step("S 15@100 o2", {"A#2 S 15@100 o2", "T 2>1 10@100 m"});
    r.book("-", "5@100");
    CHECK(r.eng.order(2)->leaves == 5);
}

TEST_CASE("partial fill: maker larger than taker keeps its remainder") {
    Rig r;
    r.step("B 10@100 o1", {"A#1 B 10@100 o1"});
    r.step("S 4@100 o2", {"A#2 S 4@100 o2", "T 2>1 4@100 t"});
    r.book("6@100", "-");
    CHECK(r.eng.order(1)->leaves == 6);
}

TEST_CASE("sweep three levels, best price first, remainder rests at the limit") {
    Rig r;
    r.step("S 5@101 o1", {"A#1 S 5@101 o1"});
    r.step("S 5@102 o2", {"A#2 S 5@102 o2"});
    r.step("S 5@103 o3", {"A#3 S 5@103 o3"});
    r.step("B 12@103 o4", {"A#4 B 12@103 o4", "T 4>1 5@101 m", "T 4>2 5@102 m", "T 4>3 2@103 t"});
    r.book("-", "3@103");
    r.step("B 20@103 o4", {"A#5 B 20@103 o4", "T 5>3 3@103 m"});
    r.book("17@103", "-");
}

TEST_CASE("FIFO within a price level") {
    Rig r;
    r.step("S 3@100 o1", {"A#1 S 3@100 o1"});
    r.step("S 3@100 o2", {"A#2 S 3@100 o2"});
    r.step("B 4@100 o3", {"A#3 B 4@100 o3", "T 3>1 3@100 m", "T 3>2 1@100 t"});
    CHECK(r.eng.order(2)->leaves == 2);
    r.book("-", "2@100");
}

TEST_CASE("trades print at the maker's price, price priority beats time") {
    Rig r;
    r.step("S 5@102 o1", {"A#1 S 5@102 o1"});
    r.step("S 5@101 o2", {"A#2 S 5@101 o2"});
    r.step("B 6@105 o3", {"A#3 B 6@105 o3", "T 3>2 5@101 m", "T 3>1 1@102 t"});
    r.book("-", "4@102");
}

TEST_CASE("bid priority: highest price first, then time") {
    Rig r;
    r.step("B 5@99 o1", {"A#1 B 5@99 o1"});
    r.step("B 5@100 o2", {"A#2 B 5@100 o2"});
    r.step("B 5@100 o3", {"A#3 B 5@100 o3"});
    r.step("S 12@98 o4", {"A#4 S 12@98 o4", "T 4>2 5@100 m", "T 4>3 5@100 m", "T 4>1 2@99 t"});
    r.book("3@99", "-");
}

TEST_CASE("a non-crossing pair never trades") {
    Rig r;
    r.step("B 10@99 o1", {"A#1 B 10@99 o1"});
    r.step("S 10@100 o2", {"A#2 S 10@100 o2"});
    r.book("10@99", "10@100");
}

TEST_CASE("validation: bad quantity") {
    Rig r;
    r.step("B 0@100 o1", {"R:BadQty"});
    r.step("B -5@100 o1", {"R:BadQty"});
    r.step("B 1000001@100 o1", {"R:BadQty"});  // > max_order_qty
    r.step("B 1000000@100 o1", {"A#1 B 1000000@100 o1"});  // == max_order_qty is fine
    r.book("1000000@100", "-");
}

TEST_CASE("validation: bad and out-of-range price") {
    Rig r;
    r.step("B 10@nopx o1", {"R:BadPx"});
    r.step("B 10@0 o1", {"R:PxOutOfRange"});
    r.step("B 10@201 o1", {"R:PxOutOfRange"});
    r.step("B 10@-5 o1", {"R:PxOutOfRange"});
    r.step("B 10@1 o1", {"A#1 B 10@1 o1"});  // both ends of the range are valid
    r.step("S 10@200 o1", {"A#2 S 10@200 o1"});
    r.book("10@1", "10@200");
}

TEST_CASE("order ids are assigned to accepted orders only and are never reused") {
    Rig r;
    OrderId id = 99;
    r.run("B 0@100 o1", &id);
    CHECK(id == 0);
    r.run("B 5@100 o1", &id);
    CHECK(id == 1);
    r.run("S 5@100 o2", &id);  // fills, id 2 is consumed
    CHECK(id == 2);
    r.run("B 5@100 o1", &id);
    CHECK(id == 3);
}

TEST_CASE("event sequence numbers increase by one per event, trade match_seq per trade") {
    Engine e({1u << 10});
    e.add_symbol(spec(1));
    VectorSink s;
    Command c = parse("S 5@100 o1", 1);
    e.submit(c, s);
    c = parse("S 5@100 o2", 2);
    e.submit(c, s);
    c = parse("B 8@100 o3", 3);
    e.submit(c, s);
    REQUIRE(s.events.size() == 5);
    for (std::size_t i = 0; i < s.events.size(); ++i) CHECK(s.events[i].seq == i + 1);
    CHECK(s.events[3].trade.match_seq == 1);
    CHECK(s.events[4].trade.match_seq == 2);
    CHECK(e.next_seq() == 6);
    CHECK(s.events[4].ts == 3);
}

TEST_CASE("trade event carries both owners, sides and done flags") {
    Rig r;
    r.run("B 5@100 o7");
    Command c = parse("S 3@100 o9", 5000);
    VectorSink s;
    r.eng.submit(c, s);
    REQUIRE(s.events.size() == 2);
    const Trade& t = s.events[1].trade;
    CHECK(t.taker == 2);
    CHECK(t.maker == 1);
    CHECK(t.taker_owner == 9);
    CHECK(t.maker_owner == 7);
    CHECK(t.taker_side == Side::Sell);
    CHECK(t.px == 100);
    CHECK(t.qty == 3);
    CHECK(!t.maker_done);
    CHECK(t.taker_done);
    CHECK(!t.auction);
}
