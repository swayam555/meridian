// Hand scenarios: post-only (reject on cross, never slide) and its illegal combinations.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("post-only that would cross is rejected, not slid") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 5@100 o2 post", {"R:PostOnlyWouldCross"});
    r.step("B 5@105 o2 post", {"R:PostOnlyWouldCross"});
    r.book("-", "5@100");
    r.step("S 3@100 o2 post", {"A#2 S 3@100 o2"});  // same side as the resting ask: no cross
}

TEST_CASE("post-only that does not cross rests and then behaves like any maker") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 5@99 o2 post", {"A#2 B 5@99 o2"});
    r.step("S 2@99 o3", {"A#3 S 2@99 o3", "T 3>2 2@99 t"});
    r.book("3@99", "5@100");
}

TEST_CASE("post-only on an empty book rests; sell side mirrors buy side") {
    Rig r;
    r.step("S 5@100 o1 post", {"A#1 S 5@100 o1"});
    r.step("S 5@99 o1 post gtc", {"A#2 S 5@99 o1"});
    r.step("B 5@99 o2 post", {"R:PostOnlyWouldCross"});
    r.step("B 5@98 o2 post", {"A#3 B 5@98 o2"});
    r.step("S 5@98 o2 post", {"R:PostOnlyWouldCross"});
}

TEST_CASE("post-only is illegal with IOC, FOK and market, and unknown flag bits are rejected") {
    Rig r;
    r.step("B 5@100 o1 post ioc", {"R:BadTifForType"});
    r.step("B 5@100 o1 post fok", {"R:BadTifForType"});
    r.step("BM 5 o1 post", {"R:BadTifForType"});
    Command c = parse("B 5@100 o1", 1);
    c.n.flags = 2;
    VectorSink s;
    CHECK(r.eng.submit(c, s) == 0);
    REQUIRE(s.events.size() == 1);
    CHECK(s.events[0].reject == Reject::BadTifForType);
    r.book("-", "-");
}

TEST_CASE("post-only validation order: bad quantity is reported before the cross check") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 0@100 o2 post", {"R:BadQty"});
}
