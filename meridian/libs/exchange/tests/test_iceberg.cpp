// WP-07 rule 8 (icebergs), derived by hand from ARCHITECTURE 6.4 before the implementation was written.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("qty 100 display 10: depth shows 10; a 25-lot taker takes slice, the order behind, then the refill") {
    Rig r;
    r.step("S 100@100 d10 o1", {"A#1 S 100@100 o1"});
    r.book("-", "10@100");
    r.run("S 5@100 o2");
    r.book("-", "15@100");
    r.step("B 25@100 o3", {"A#3 B 25@100 o3", "T 3>1 10@100", "IR#1 10@100", "T 3>2 5@100 m", "T 3>1 10@100 t", "IR#1 10@100"});
    r.book("-", "10@100");
    const auto o = r.eng.order(1);
    REQUIRE(o.has_value());
    CHECK(o->leaves == 80);
    CHECK(o->display == 10);
    CHECK(o->hidden == 70);
    CHECK(r.eng.book(1).queue_ahead(1) == 0);
}

TEST_CASE("a partially filled slice keeps its priority") {
    Rig r;
    r.run("S 20@100 d10 o1");
    r.run("S 5@100 o2");
    r.step("B 4@100 o3", {"A#3 B 4@100 o3", "T 3>1 4@100 t"});
    CHECK(r.eng.book(1).queue_ahead(2) == 6);
    CHECK(r.eng.order(1)->hidden == 10);
    r.book("-", "11@100");
}

TEST_CASE("the last slice is the remainder; maker_done only when nothing hidden is left") {
    Rig r;
    r.run("S 25@100 d10 o1");
    r.step("B 30@100 o2", {"A#2 B 30@100 o2", "T 2>1 10@100", "IR#1 10@100", "T 2>1 10@100", "IR#1 5@100", "T 2>1 5@100 m"});
    r.book("5@100", "-");
}

TEST_CASE("an aggressive iceberg matches with its full quantity and rests showing one slice") {
    Rig r;
    r.run("S 7@100 o1");
    r.step("B 20@100 d5 o2", {"A#2 B 20@100 o2", "T 2>1 7@100 m"});
    r.book("5@100", "-");
    CHECK(r.eng.order(2)->leaves == 13);
    CHECK(r.eng.order(2)->hidden == 8);
}

TEST_CASE("Accepted carries the display cap in leaves") {
    Rig r;
    VectorSink s;
    r.eng.submit(parse("B 20@90 d5 o1", 1), s);
    REQUIRE(s.events.size() == 1);
    CHECK(s.events[0].qty == 20);
    CHECK(s.events[0].leaves == 5);
}

TEST_CASE("FOK counts hidden quantity, because the sweep can consume it") {
    Rig r;
    r.run("S 30@100 d5 o1");
    r.step("B 31@100 fok o2", {"R:FokNotFillable"});
    const auto got = r.run("B 30@100 fok o2");
    REQUIRE(got.size() == 12);  // Accepted, 6 trades, 5 refills
    CHECK(got.back() == "T 2>1 5@100 m t");
    r.book("-", "-");
}

TEST_CASE("STP CancelOldest removes the whole iceberg, hidden included") {
    Rig r;
    r.run("S 30@100 d5 g1 o1");
    r.step("B 3@100 g1 co o2", {"A#2 B 3@100 o2", "C#1 30 Stp"});
    r.book("3@100", "-");
}

TEST_CASE("STP Decrement works on the visible slice, refilling like a fill") {
    Rig r;
    r.run("S 12@100 d5 g1 o1");
    r.step("B 8@100 g1 dec o2", {"A#2 B 8@100 o2", "C#1 5 left7 Stp", "IR#1 5@100", "C#2 5 left3 Stp", "C#1 3 left4 Stp",
                                 "C#2 3 Stp"});
    r.book("-", "2@100");
    CHECK(r.eng.order(1)->leaves == 4);
    CHECK(r.eng.order(1)->hidden == 2);
}

TEST_CASE("modify: shrinking keeps priority and eats hidden first; anything else re-queues with a fresh slice") {
    Rig r;
    r.run("S 30@100 d10 o1");
    r.run("S 5@100 o2");
    r.step("M o1 #1 12@100", {"P#1 12@100"});
    CHECK(r.eng.order(1)->display == 10);
    CHECK(r.eng.order(1)->hidden == 2);
    CHECK(r.eng.book(1).queue_ahead(1) == 0);
    r.step("M o1 #1 6@100", {"P#1 6@100"});
    CHECK(r.eng.order(1)->display == 6);
    CHECK(r.eng.order(1)->hidden == 0);
    r.book("-", "11@100");
    r.step("M o1 #1 40@100", {"P#1 40@100"});
    CHECK(r.eng.book(1).queue_ahead(1) == 5);
    CHECK(r.eng.order(1)->display == 10);
    CHECK(r.eng.order(1)->hidden == 30);
    r.book("-", "15@100");
}

TEST_CASE("modify down on a partly filled slice keeps the visible remainder") {
    Rig r;
    r.run("S 30@100 d10 o1");
    r.run("B 4@100 o2");  // visible 6, hidden 20
    r.step("M o1 #1 23@100", {"P#1 23@100"});
    CHECK(r.eng.order(1)->display == 6);
    CHECK(r.eng.order(1)->hidden == 17);
}

TEST_CASE("iceberg validation") {
    Rig r;
    r.step("B 20@100 d5 ioc o1", {"R:BadTifForType"});
    r.step("B 20@100 d5 fok o1", {"R:BadTifForType"});
    r.step("BM 20 d5 o1", {"R:BadTifForType"});
    r.step("BS 20 ^100 d5 o1", {"R:BadTifForType"});
    r.step("BP 20 pri+0 d5 o1", {"R:Unsupported"});
    r.step("B 20@100 d-1 o1", {"R:BadQty"});
    r.run("B 20@100 d20 o1");  // display >= qty is a plain order
    CHECK(r.eng.order(1)->hidden == 0);
    r.run("B 20@100 d50 o1");
    CHECK(r.eng.order(2)->hidden == 0);
    SymbolSpec s = spec(1);
    s.lot = 5;
    Rig l({s});
    l.step("B 20@100 d7 o1", {"R:BadQty"});
    l.step("B 20@100 d10 o1", {"A#1 B 20@100 o1"});
}

TEST_CASE("cancel removes hidden quantity too; post-only icebergs are allowed") {
    Rig r;
    r.step("B 30@99 d5 post o1", {"A#1 B 30@99 o1"});
    r.step("X o1 #1", {"C#1 30 User"});
    r.book("-", "-");
}

TEST_CASE("refills do not consume sweep levels") {
    SymbolSpec s = spec(1);
    s.max_sweep_levels = 1;
    Rig r({s});
    r.run("S 15@100 d5 o1");
    r.run("S 5@101 o2");
    r.step("BM 20 o3", {"A#3 B 20@mkt o3", "T 3>1 5@100", "IR#1 5@100", "T 3>1 5@100", "IR#1 5@100", "T 3>1 5@100 m",
                        "C#3 5 SweepLimit"});
}

TEST_CASE("a stop-limit iceberg rests showing its slice after triggering") {
    Rig r;
    r.run("S 1@105 o1");
    r.run("BL 20@105 ^105 d5 o2");
    r.step("B 1@105 o3", {"A#3 B 1@105 o3", "T 3>1 1@105 m t", "ST#2 20@105"});
    r.book("5@105", "-");
    CHECK(r.eng.order(2)->hidden == 15);
}
