// Hand scenarios: modify (rule 5: shrink in place keeps priority, anything else re-queues) and cancel.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("modify down at the same price keeps time priority") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@100 o2");
    r.step("M o1 #1 3@100", {"P#1 3@100"});
    r.step("S 4@100 o3", {"A#3 S 4@100 o3", "T 3>1 3@100 m", "T 3>2 1@100 t"});
    r.book("4@100", "-");
}

TEST_CASE("modify up loses time priority") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@100 o2");
    r.step("M o1 #1 6@100", {"P#1 6@100"});
    r.step("S 4@100 o3", {"A#3 S 4@100 o3", "T 3>2 4@100 t"});
    r.book("7@100", "-");
}

TEST_CASE("modify to the same quantity at the same price re-queues (rule 5: every other case)") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@100 o2");
    r.step("M o1 #1 5@100", {"P#1 5@100"});
    r.step("S 5@100 o3", {"A#3 S 5@100 o3", "T 3>2 5@100 m t"});
}

TEST_CASE("modify price moves the order to the new level at the back of the queue") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@99 o2");
    r.step("M o1 #1 5@99", {"P#1 5@99"});
    r.book("10@99", "-");
    r.step("S 6@99 o3", {"A#3 S 6@99 o3", "T 3>2 5@99 m", "T 3>1 1@99 t"});
}

TEST_CASE("modify price down to a smaller quantity is a re-add, not an in-place shrink") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@100 o2");
    r.step("M o1 #1 3@100", {"P#1 3@100"});  // in place
    r.step("M o2 #2 3@99", {"P#2 3@99"});    // different price: re-add
    r.book("3@100,3@99", "-");
}

TEST_CASE("modify to a crossing price trades as a taker, same OrderId") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@100 o2");
    r.step("M o1 #1 5@100", {"P#1 5@100", "T 1>2 5@100 m t"});
    r.book("-", "-");
    CHECK(!r.eng.order(1).has_value());
}

TEST_CASE("modify to a crossing price with leftover rests the remainder") {
    Rig r;
    r.run("B 8@99 o1");
    r.run("S 5@100 o2");
    r.step("M o1 #1 8@100", {"P#1 8@100", "T 1>2 5@100 m"});
    r.book("3@100", "-");
    CHECK(r.eng.order(1)->leaves == 3);
}

TEST_CASE("modify to quantity 0 (or less) is a cancel") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("M o1 #1 0@100", {"C#1 5 User"});
    r.book("-", "-");
    r.run("B 5@100 o1");
    r.step("M o1 #2 -3@100", {"C#2 5 User"});
}

TEST_CASE("modify rejections") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("M o1 #9 5@100", {"R:UnknownOrder#9"});
    r.step("M o2 #1 5@100", {"R:NotOwner#1"});
    r.step("M o1 #1 1000001@100", {"R:BadQty#1"});
    r.step("M o1 #1 5@201", {"R:PxOutOfRange#1"});
    r.step("M o1 #1 5@nopx", {"R:BadPx#1"});
    r.step("M o1 #1 5@100 s2", {"R:UnknownSymbol#1"});
    r.book("5@100", "-");
    CHECK(r.eng.order(1)->leaves == 5);
}

TEST_CASE("modify of a partially filled order: quantity is the new total remaining") {
    Rig r;
    r.run("B 10@100 o1");
    r.run("S 6@100 o2");
    r.run("B 4@100 o3");
    CHECK(r.eng.order(1)->leaves == 4);
    r.step("M o1 #1 4@100", {"P#1 4@100"});  // equal to leaves: re-queue
    r.step("S 5@100 o4", {"A#4 S 5@100 o4", "T 4>3 4@100 m", "T 4>1 1@100 t"});
    r.step("M o1 #1 6@100", {"P#1 6@100"});  // up from 3 left to 6 total
    CHECK(r.eng.order(1)->leaves == 6);
}

TEST_CASE("a post-only order modified to a crossing price is rejected and left alone") {
    Rig r;
    r.run("S 5@100 o1");
    r.run("B 5@99 o2 post");
    r.step("M o2 #2 5@100", {"R:PostOnlyWouldCross#2"});
    r.step("M o2 #2 2@99", {"P#2 2@99"});
    r.book("2@99", "5@100");
}

TEST_CASE("cancel removes the order and its level") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 3@100 o2");
    r.step("X o1 #1", {"C#1 5 User"});
    r.book("3@100", "-");
    r.step("X o2 #2", {"C#2 3 User"});
    r.book("-", "-");
    CHECK(!r.eng.order(2).has_value());
}

TEST_CASE("cancel: unknown order, wrong owner, already filled, wrong symbol") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("X o1 #7", {"R:UnknownOrder#7"});
    r.step("X o2 #1", {"R:NotOwner#1"});
    r.book("5@100", "-");
    r.run("S 5@100 o2");
    r.step("X o1 #1", {"R:UnknownOrder#1"});
    r.step("X o1 #1 s3", {"R:UnknownSymbol#1"});
}

TEST_CASE("cancel of a partially filled order reports the remaining quantity") {
    Rig r;
    r.run("B 10@100 o1");
    r.run("S 6@100 o2");
    r.step("X o1 #1", {"C#1 4 User"});
}

TEST_CASE("cancelling the best level exposes the next one") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@98 o1");
    r.run("B 5@99 o1");
    r.step("X o1 #1", {"C#1 5 User"});
    CHECK(r.eng.book(1).best_bid() == 99);
    r.book("5@99,5@98", "-");
}

TEST_CASE("order ids 0 and 2^64-1 are unknown, not aliases of an empty or deleted map slot") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("B 5@99 o1");
    r.run("X o1 #2");  // leaves a tombstone
    r.step("X o1 #0", {"R:UnknownOrder"});
    r.step("X o1 #18446744073709551615", {"R:UnknownOrder#18446744073709551615"});
    r.step("M o1 #0 3@100", {"R:UnknownOrder"});
    r.step("M o1 #18446744073709551615 3@100", {"R:UnknownOrder#18446744073709551615"});
    CHECK(!r.eng.order(0).has_value());
    CHECK(r.eng.book(1).queue_ahead(0) == -1);
    r.book("5@100", "-");
}
