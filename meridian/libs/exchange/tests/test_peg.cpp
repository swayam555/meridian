// WP-07 rule 9 (pegs), derived by hand from ARCHITECTURE 6.4 before the implementation was written.
// Reading used where the rule is silent: only pegs whose target price changed move (and lose priority).
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("Primary+0 follows the best bid and goes to the back on every reprice") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("BP 3 pri+0 o2", {"A#2 B 3@100 o2"});
    r.book("8@100", "-");
    r.step("B 2@101 o3", {"A#3 B 2@101 o3", "PR#2 @101"});
    r.book("5@101,5@100", "-");
    CHECK(r.eng.book(1).queue_ahead(2) == 2);
    r.step("X o3 #3", {"C#3 2 User", "PR#2 @100"});
    r.book("8@100", "-");
    CHECK(r.eng.book(1).queue_ahead(2) == 5);
    CHECK(r.eng.order(2)->type == OrdType::Peg);
}

TEST_CASE("Primary with an offset, both sides") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("S 5@104 o1");
    r.step("BP 1 pri-1 o2", {"A#3 B 1@99 o2"});
    r.step("SP 1 pri+2 o2", {"A#4 S 1@106 o2"});
}

TEST_CASE("Mid rounds down for buys and up for sells") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@101 o1");
    r.step("BP 1 mid+0 o2", {"A#3 B 1@100 o2"});  // spread 2: exactly the mid
    Rig q;
    q.run("B 5@99 o1");
    q.run("S 5@102 o1");
    q.step("BP 1 mid+0 o2", {"A#3 B 1@100 o2"});
    q.step("SP 1 mid+0 o3", {"A#4 S 1@101 o3"});
}

TEST_CASE("two Mid pegs on an even spread meet at the mid and trade") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@101 o1");
    r.run("BP 1 mid+0 o2");
    r.step("SP 1 mid+0 o3", {"A#4 S 1@100 o3", "T 4>3 1@100 m t"});
}

TEST_CASE("Market pegs never cross: clamped one tick inside") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@101 o1");
    r.step("BP 1 mkt+0 o2", {"A#3 B 1@100 o2"});  // 101 - 0 clamped to 100
    r.step("BP 1 mkt+5 o2", {"A#4 B 1@96 o2"});
    r.step("SP 1 mkt+0 o3", {"A#5 S 1@101 o3"});  // 99 + 0 -> 100 by the reference, 101 because of the buy peg at 100
    r.step("SP 1 mkt+5 o3", {"A#6 S 1@104 o3"});
}

TEST_CASE("Market peg follows the opposite best") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@101 o1");
    r.run("BP 1 mkt+0 o2");  // #3 at 100
    r.step("S 5@103 o1", {"A#4 S 5@103 o1"});  // reference unchanged: nothing moves
    r.step("X o1 #2", {"C#2 5 User", "PR#3 @102"});
    r.book("1@102,5@99", "5@103");
}

TEST_CASE("an empty reference parks a resting peg; pegs are excluded from the reference") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("BP 3 pri+0 o2");
    r.step("X o1 #1", {"C#1 5 User", "PR#2 parked"});
    r.book("-", "-");
    REQUIRE(r.eng.order(2).has_value());
    CHECK(!r.eng.order(2)->resting);
    CHECK(r.eng.order(2)->leaves == 3);
    CHECK(r.eng.book(1).queue_ahead(2) == -1);
    r.step("S 1@100 o3", {"A#3 S 1@100 o3"});  // does not meet the parked peg
    r.step("B 5@99 o1", {"A#4 B 5@99 o1", "PR#2 @99"});
    CHECK(r.eng.book(1).queue_ahead(2) == 5);
    r.book("8@99", "1@100");
}

TEST_CASE("a peg entered with no reference is cancelled; another peg is not a reference") {
    Rig r;
    r.step("BP 3 pri+0 o2", {"A#1 B 3@mkt o2", "C#1 3 MarketNoLiquidity"});
    r.run("B 5@100 o1");
    r.run("BP 1 pri+5 o2");  // at 105; the only real bid is 100
    r.step("BP 1 pri+0 o3", {"A#4 B 1@100 o3"});
    r.step("BP 1 mid+0 o3", {"A#5 B 1@mkt o3", "C#5 1 MarketNoLiquidity"});
}

TEST_CASE("a reprice may match") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("S 5@102 o1");
    r.step("BP 3 pri+1 o2", {"A#3 B 3@101 o2"});
    r.step("B 1@101 o3", {"A#4 B 1@101 o3", "PR#3 @102", "T 3>2 3@102 t"});
    r.book("1@101,5@100", "2@102");
}

TEST_CASE("an aggressive peg matches at entry") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("S 2@102 o1");
    r.step("BP 3 pri+2 o2", {"A#3 B 3@102 o2", "T 3>2 2@102 m"});
    // the ask side is now empty; the remainder rests at 102
    r.book("1@102,5@100", "-");
}

TEST_CASE("pegs are repriced in OrderId order") {
    Rig r;
    r.run("B 5@100 o1");
    r.run("BP 1 pri+0 o2");
    r.run("BP 1 pri+0 o3");
    r.step("B 1@101 o1", {"A#4 B 1@101 o1", "PR#2 @101", "PR#3 @101"});
    CHECK(r.eng.book(1).queue_ahead(2) == 1);
    CHECK(r.eng.book(1).queue_ahead(3) == 2);
}

TEST_CASE("peg validation and modify") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("BP 1 o1", {"R:BadPx"});
    r.step("BP 1 pri+0 ioc o1", {"R:BadTifForType"});
    r.step("BP 1 pri+0 fok o1", {"R:BadTifForType"});
    r.step("BP 1 pri+0 post o1", {"R:BadTifForType"});
    r.step("BP 1 pri+99999999 o1", {"R:PxOutOfRange"});
    r.run("BP 6 pri+0 o2");  // #2
    r.run("B 2@100 o3");     // #3 behind the peg
    r.step("M o2 #2 4@7", {"P#2 4@100"});  // new_px is ignored for a peg; shrink keeps priority
    CHECK(r.eng.book(1).queue_ahead(2) == 5);
    r.step("M o2 #2 8@7", {"P#2 8@100"});
    CHECK(r.eng.book(1).queue_ahead(2) == 7);
    r.step("X o2 #2", {"C#2 8 User"});
}

TEST_CASE("a peg price outside the symbol range is clamped into it") {
    Rig r;
    r.run("B 5@199 o1");
    r.step("BP 1 pri+5 o2", {"A#2 B 1@200 o2"});
}
