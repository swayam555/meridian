// WP-07 rule 7 (stops), derived by hand from ARCHITECTURE 6.4 before the implementation was written.
// Reading used where the rule is silent: triggers are evaluated only after something printed a trade.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("buy stop at 105: a trade at 104 does not trigger it, a trade at 105 does") {
    Rig r;
    r.step("S 5@104 o1", {"A#1 S 5@104 o1"});
    r.step("S 5@105 o1", {"A#2 S 5@105 o1"});
    r.step("BS 3 ^105 o2", {"A#3 B 3@mkt o2"});
    r.book("-", "5@104,5@105");
    r.step("B 5@104 o3", {"A#4 B 5@104 o3", "T 4>1 5@104 m t"});
    r.step("B 1@105 o3", {"A#5 B 1@105 o3", "T 5>2 1@105 t", "ST#3 3@mkt", "T 3>2 3@105 t"});
    r.book("-", "1@105");
    CHECK(!r.eng.order(3).has_value());
}

TEST_CASE("sell stop is symmetric") {
    Rig r;
    r.run("B 5@96 o1");
    r.run("B 5@95 o1");
    r.step("SS 3 ^95 o2", {"A#3 S 3@mkt o2"});
    r.step("S 5@96 o3", {"A#4 S 5@96 o3", "T 4>1 5@96 m t"});
    r.step("S 1@95 o3", {"A#5 S 1@95 o3", "T 5>2 1@95 t", "ST#3 3@mkt", "T 3>2 3@95 t"});
    r.book("1@95", "-");
}

TEST_CASE("a stop never triggers on its own submission, nor without a new trade") {
    Rig r;
    r.run("S 1@105 o1");
    r.run("B 1@105 o2");  // last trade 105
    r.run("S 5@106 o1");
    r.step("BS 3 ^105 o3", {"A#4 B 3@mkt o3"});
    r.step("B 0@100 o4", {"R:BadQty"});
    r.step("B 1@50 o4", {"A#5 B 1@50 o4"});
    r.book("1@50", "5@106");
    r.step("B 1@106 o2", {"A#6 B 1@106 o2", "T 6>3 1@106 t", "ST#4 3@mkt", "T 4>3 3@106 t"});
}

TEST_CASE("stop-limit rests after triggering and keeps its OrderId") {
    Rig r;
    r.run("S 2@105 o1");
    r.step("BL 5@105 ^105 o2", {"A#2 B 5@105 o2"});
    r.book("-", "2@105");
    REQUIRE(r.eng.order(2).has_value());
    CHECK(r.eng.order(2)->type == OrdType::StopLimit);
    CHECK(!r.eng.order(2)->resting);
    CHECK(r.eng.order(2)->leaves == 5);
    r.step("B 1@105 o3", {"A#3 B 1@105 o3", "T 3>1 1@105 t", "ST#2 5@105", "T 2>1 1@105 m"});
    r.book("4@105", "-");
    CHECK(r.eng.order(2)->type == OrdType::Limit);
    CHECK(r.eng.order(2)->resting);
    CHECK(r.eng.order(2)->leaves == 4);
}

TEST_CASE("buy stops fire lowest stop first, ties by OrderId") {
    Rig r;
    r.run("S 100@106 o1");
    r.run("BS 1 ^106 o2");
    r.run("BS 1 ^105 o3");
    r.run("BS 1 ^105 o4");
    r.step("B 1@106 o5", {"A#5 B 1@106 o5", "T 5>1 1@106 t", "ST#3 1@mkt", "T 3>1 1@106 t", "ST#4 1@mkt", "T 4>1 1@106 t",
                          "ST#2 1@mkt", "T 2>1 1@106 t"});
}

TEST_CASE("sell stops fire highest stop first, ties by OrderId") {
    Rig r;
    r.run("B 100@94 o1");
    r.run("SS 1 ^94 o2");
    r.run("SS 1 ^95 o3");
    r.run("SS 1 ^95 o4");
    r.step("S 1@94 o5", {"A#5 S 1@94 o5", "T 5>1 1@94 t", "ST#3 1@mkt", "T 3>1 1@94 t", "ST#4 1@mkt", "T 4>1 1@94 t",
                         "ST#2 1@mkt", "T 2>1 1@94 t"});
}

TEST_CASE("eligible buy stops are queued before eligible sell stops") {
    Rig r;
    r.run("S 10@100 o1");
    r.run("B 10@90 o1");
    r.step("SS 1 ^110 o2", {"A#3 S 1@mkt o2"});
    r.step("BS 1 ^100 o2", {"A#4 B 1@mkt o2"});
    r.step("B 1@100 o3", {"A#5 B 1@100 o3", "T 5>1 1@100 t", "ST#4 1@mkt", "T 4>1 1@100 t", "ST#3 1@mkt", "T 3>2 1@90 t"});
}

namespace {
// bids of 1 lot at 100..80 (ids 1..21), sell stops of 1 lot at 100..81 (ids 22..41); each fill triggers the next.
void ladder(Rig& r) {
    for (int p = 100; p >= 80; --p) r.run("B 1@" + std::to_string(p) + " o1");
    for (int p = 100; p >= 81; --p) r.run("SS 1 ^" + std::to_string(p) + " o2");
}
std::vector<std::string> links(int first_stop, int n) {  // events of n triggered stops starting at stop #first_stop
    std::vector<std::string> v;
    for (int k = 0; k < n; ++k) {
        const int stop = first_stop + k, bid = stop - 20, px = 101 - bid;
        v.push_back("ST#" + std::to_string(stop) + " 1@mkt");
        v.push_back("T " + std::to_string(stop) + ">" + std::to_string(bid) + " 1@" + std::to_string(px) + " m t");
    }
    return v;
}
SymbolSpec capped() {
    SymbolSpec s = spec(1);
    s.max_stop_cascade = 5;
    return s;
}
std::vector<std::string> operator+(std::vector<std::string> a, const std::vector<std::string>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
}  // namespace

TEST_CASE("cascade of 20 sell stops with cap 5: 5 now, the rest carried and processed before the next command") {
    Rig r({capped()});
    ladder(r);
    auto got = r.run("S 1@100 o3");  // id 42
    CHECK(got == std::vector<std::string>{"A#42 S 1@100 o3", "T 42>1 1@100 m t"} + links(22, 5));
    got = r.run("B 1@1 o9");
    CHECK(got == links(27, 5) + std::vector<std::string>{"A#43 B 1@1 o9"});
    got = r.run("B 1@2 o9");
    CHECK(got == links(32, 5) + std::vector<std::string>{"A#44 B 1@2 o9"});
    got = r.run("B 0@2 o9");  // even a rejected command carries the cascade forward first
    CHECK(got == links(37, 5) + std::vector<std::string>{"R:BadQty"});
    r.step("B 1@3 o9", {"A#45 B 1@3 o9"});
    r.book("1@3,1@2,1@1", "-");  // all 21 original bids were consumed
}

TEST_CASE("a carried stop is processed before a cancel aimed at it; one beyond the cap can still be cancelled") {
    Rig r({capped()});
    ladder(r);
    r.run("S 1@100 o3");
    auto got = r.run("X o2 #27");
    CHECK(got == links(27, 5) + std::vector<std::string>{"R:UnknownOrder#27"});
    got = r.run("X o2 #37");  // 32 is pending, 37 is not yet triggered: carried 32..36 run, then 37 is cancelled
    CHECK(got == links(32, 5) + std::vector<std::string>{"C#37 1 User"});
}

TEST_CASE("stop validation") {
    Rig r;
    r.step("BS 1 o1", {"R:BadPx"});
    r.step("BS 1 ^500 o1", {"R:PxOutOfRange"});
    r.step("BL 1 ^100 o1", {"R:BadPx"});
    r.step("BL 1@500 ^100 o1", {"R:PxOutOfRange"});
    r.step("BS 1 ^100 ioc o1", {"R:BadTifForType"});
    r.step("BS 1 ^100 fok o1", {"R:BadTifForType"});
    r.step("BL 1@100 ^100 ioc o1", {"R:BadTifForType"});
    r.step("BS 1 ^100 post o1", {"R:BadTifForType"});
    r.step("BS 0 ^100 o1", {"R:BadQty"});
}

TEST_CASE("a triggered stop with nothing to hit is cancelled MarketNoLiquidity") {
    Rig r;
    r.run("S 1@105 o1");
    r.run("BS 3 ^105 o2");
    r.step("B 1@105 o3", {"A#3 B 1@105 o3", "T 3>1 1@105 m t", "ST#2 3@mkt", "C#2 3 MarketNoLiquidity"});
}

TEST_CASE("untriggered stops: cancel works, modify is Unsupported, modify to zero cancels") {
    Rig r;
    r.run("BS 3 ^105 o2");
    r.run("BL 3@105 ^105 o2");
    r.step("M o2 #1 5@100", {"R:Unsupported#1"});
    r.step("M o3 #1 5@100", {"R:NotOwner#1"});
    r.step("X o3 #1", {"R:NotOwner#1"});
    r.step("X o2 #1", {"C#1 3 User"});
    r.step("M o2 #2 0@100", {"C#2 3 User"});
    CHECK(!r.eng.order(2).has_value());
}

TEST_CASE("a triggered order applies its stored STP settings") {
    Rig r;
    r.run("S 5@105 o1 g1");
    r.run("BS 3 ^105 o1 g1 cn");
    r.step("B 1@105 o3", {"A#3 B 1@105 o3", "T 3>1 1@105 t", "ST#2 3@mkt", "C#2 3 Stp"});
}
