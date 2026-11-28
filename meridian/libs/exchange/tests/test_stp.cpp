// Hand scenarios: self-trade prevention, every mode, decided per maker at match time with the taker's mode.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("CancelNewest: trades with others first, then cancels the taker's remainder at the first conflict") {
    Rig r;
    r.run("S 3@100 o3");
    r.run("S 5@100 o1 g1");
    r.step("B 8@100 o2 g1 cn", {"A#3 B 8@100 o2", "T 3>1 3@100 m", "C#3 5 Stp"});
    r.book("-", "5@100");
}

TEST_CASE("CancelOldest: cancels the resting order and keeps matching") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.run("S 5@101 o4");
    r.step("B 8@101 o2 g1 co", {"A#3 B 8@101 o2", "C#1 5 Stp", "T 3>2 5@101 m"});
    r.book("3@101", "-");
}

TEST_CASE("CancelOldest cancels every conflicting maker it meets") {
    Rig r;
    r.run("S 2@100 o1 g1");
    r.run("S 2@100 o1 g1");
    r.run("S 2@100 o1 g1");
    r.step("B 10@100 o2 g1 co", {"A#4 B 10@100 o2", "C#1 2 Stp", "C#2 2 Stp", "C#3 2 Stp"});
    r.book("10@100", "-");
}

TEST_CASE("CancelBoth: cancels the maker and the taker's remainder") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.step("B 8@100 o2 g1 cb", {"A#2 B 8@100 o2", "C#1 5 Stp", "C#2 8 Stp"});
    r.book("-", "-");
}

TEST_CASE("Decrement: taker larger, maker disappears, taker remainder rests") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.step("B 8@100 o2 g1 dec", {"A#2 B 8@100 o2", "C#1 5 Stp", "C#2 5 left3 Stp"});
    r.book("3@100", "-");
}

TEST_CASE("Decrement: taker smaller, taker disappears, maker keeps its place with less") {
    Rig r;
    r.run("S 8@100 o1 g1");
    r.step("B 5@100 o2 g1 dec", {"A#2 B 5@100 o2", "C#1 5 left3 Stp", "C#2 5 Stp"});
    r.book("-", "3@100");
}

TEST_CASE("Decrement: both reach zero, both cancelled, no trade") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.step("B 5@100 o2 g1 dec", {"A#2 B 5@100 o2", "C#1 5 Stp", "C#2 5 Stp"});
    r.book("-", "-");
    CHECK(r.eng.book(1).last_trade_px() == kNoPx);
}

TEST_CASE("Decrement then trade with the next maker") {
    Rig r;
    r.run("S 2@100 o1 g1");
    r.run("S 4@100 o5");
    r.step("B 5@100 o2 g1 dec", {"A#3 B 5@100 o2", "C#1 2 Stp", "C#3 2 left3 Stp", "T 3>2 3@100 t"});
    r.book("-", "1@100");
}

TEST_CASE("Decrement keeps the maker's queue position") {
    Rig r;
    r.run("S 6@100 o1 g1");
    r.run("S 6@100 o5");
    r.run("B 2@100 o2 g1 dec");  // id3: maker 1 shrinks to 4, still first
    r.step("B 5@100 o6", {"A#4 B 5@100 o6", "T 4>1 4@100 m", "T 4>2 1@100 t"});
}

TEST_CASE("no STP when groups differ, when the group is 0, or when the taker's mode is None") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.step("B 5@100 o2 g2 cn", {"A#2 B 5@100 o2", "T 2>1 5@100 m t"});
    r.run("S 5@100 o1");
    r.step("B 5@100 o1 cn", {"A#4 B 5@100 o1", "T 4>3 5@100 m t"});  // group 0 never conflicts
    r.run("S 5@100 o1 g1");
    r.step("B 5@100 o1 g1", {"A#6 B 5@100 o1", "T 6>5 5@100 m t"});  // mode None: same group trades
}

TEST_CASE("the taker's mode decides, the maker's mode is ignored") {
    Rig r;
    r.run("S 5@100 o1 g1 cb");
    r.step("B 5@100 o2 g1", {"A#2 B 5@100 o2", "T 2>1 5@100 m t"});
}

TEST_CASE("market and IOC takers use the STP reason, not their own cancel reason") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.step("BM 5 o2 g1 cn", {"A#2 B 5@mkt o2", "C#2 5 Stp"});
    r.step("B 5@100 o2 g1 cn ioc", {"A#3 B 5@100 o2", "C#3 5 Stp"});
    r.book("-", "5@100");
}

TEST_CASE("a modify that re-enters the book is checked for STP with the stored group and mode") {
    Rig r;
    r.run("B 5@99 o1 g1 cn");
    r.run("S 5@100 o2 g1");
    r.step("M o1 #1 5@100", {"P#1 5@100", "C#1 5 Stp"});
    r.book("-", "5@100");
    CHECK(!r.eng.order(1).has_value());
}

TEST_CASE("STP conflict deeper in the book is only reached when the quantity gets there") {
    Rig r;
    r.run("S 5@100 o9");
    r.run("S 5@101 o1 g1");
    r.step("B 5@101 o2 g1 cn", {"A#3 B 5@101 o2", "T 3>1 5@100 m t"});
    r.book("-", "5@101");
}
