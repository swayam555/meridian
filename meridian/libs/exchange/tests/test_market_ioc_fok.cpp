// Hand scenarios: market orders (sweep limit, no liquidity), IOC remainder, FOK fill / short / STP conflict.
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("market sweeps the book and never rests") {
    Rig r;
    r.run("S 5@101 o1");
    r.run("S 5@102 o2");
    r.step("BM 7 o3", {"A#3 B 7@mkt o3", "T 3>1 5@101 m", "T 3>2 2@102 t"});
    r.book("-", "3@102");
}

TEST_CASE("market into an empty book is cancelled with MarketNoLiquidity") {
    Rig r;
    r.step("BM 5 o1", {"A#1 B 5@mkt o1", "C#1 5 MarketNoLiquidity"});
    r.step("SM 5 o1", {"A#2 S 5@mkt o1", "C#2 5 MarketNoLiquidity"});
    r.book("-", "-");
}

TEST_CASE("market remainder after the book is exhausted is cancelled") {
    Rig r;
    r.run("S 5@101 o1");
    r.step("BM 8 o2", {"A#2 B 8@mkt o2", "T 2>1 5@101 m", "C#2 3 MarketNoLiquidity"});
    r.book("-", "-");
}

TEST_CASE("market with Day or Gtc is treated as IOC; sell market hits bids best first") {
    Rig r;
    r.run("B 4@99 o1");
    r.run("B 4@100 o2");
    r.step("SM 6 o3 gtc", {"A#3 S 6@mkt o3", "T 3>2 4@100 m", "T 3>1 2@99 t"});
    r.book("2@99", "-");
}

TEST_CASE("market sweep limit: stops after max_sweep_levels levels") {
    SymbolSpec s = spec(1);
    s.max_sweep_levels = 2;
    Rig r({s});
    r.run("S 1@101 o1");
    r.run("S 1@102 o1");
    r.run("S 1@103 o1");
    r.step("BM 3 o2", {"A#4 B 3@mkt o2", "T 4>1 1@101 m", "T 4>2 1@102 m", "C#4 1 SweepLimit"});
    r.book("-", "1@103");
}

TEST_CASE("market sweep limit counts levels, not orders") {
    SymbolSpec s = spec(1);
    s.max_sweep_levels = 2;
    Rig r({s});
    r.run("S 1@101 o1");
    r.run("S 1@101 o1");
    r.run("S 1@102 o1");
    r.run("S 1@103 o1");
    r.step("BM 4 o2", {"A#5 B 4@mkt o2", "T 5>1 1@101 m", "T 5>2 1@101 m", "T 5>3 1@102 m", "C#5 1 SweepLimit"});
}

TEST_CASE("IOC: unfilled remainder is cancelled") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 8@100 o2 ioc", {"A#2 B 8@100 o2", "T 2>1 5@100 m", "C#2 3 IocRemainder"});
    r.book("-", "-");
}

TEST_CASE("IOC that does not cross is cancelled whole") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 5@99 o2 ioc", {"A#2 B 5@99 o2", "C#2 5 IocRemainder"});
    r.book("-", "5@100");
}

TEST_CASE("FOK fully fillable across levels executes in full") {
    Rig r;
    r.run("S 5@100 o1");
    r.run("S 5@101 o2");
    r.step("B 8@101 o3 fok", {"A#3 B 8@101 o3", "T 3>1 5@100 m", "T 3>2 3@101 t"});
    r.book("-", "2@101");
}

TEST_CASE("FOK exact fit") {
    Rig r;
    r.run("S 5@100 o1");
    r.step("B 5@100 o2 fok", {"A#2 B 5@100 o2", "T 2>1 5@100 m t"});
}

TEST_CASE("FOK short: rejected, book untouched") {
    Rig r;
    r.run("S 5@100 o1");
    const auto h = r.eng.state_hash();
    r.step("B 8@100 o2 fok", {"R:FokNotFillable"});
    CHECK(r.eng.state_hash() == h);
    r.book("-", "5@100");
}

TEST_CASE("FOK only counts liquidity inside the limit price") {
    Rig r;
    r.run("S 5@100 o1");
    r.run("S 5@103 o2");
    r.step("B 8@101 o3 fok", {"R:FokNotFillable"});
    r.step("B 8@103 o3 fok", {"A#3 B 8@103 o3", "T 3>1 5@100 m", "T 3>2 3@103 t"});
}

TEST_CASE("FOK with an STP conflict inside the crossing range is rejected") {
    Rig r;
    r.run("S 5@100 o1 g1");
    r.run("S 5@101 o9");
    r.step("B 8@101 o2 fok g1 cn", {"R:FokNotFillable"});  // only 5 lots outside group 1
    r.step("B 4@101 o2 fok g1 cn", {"R:FokStpConflict"});  // enough outside the group, but a conflict in range
    r.step("B 8@101 o2 fok g2 cn", {"A#3 B 8@101 o2", "T 3>1 5@100 m", "T 3>2 3@101 t"});
}

TEST_CASE("FOK STP conflict anywhere in the crossing range rejects, even beyond the quantity needed") {
    Rig r;
    r.run("S 5@100 o9");
    r.run("S 5@101 o1 g1");
    r.step("B 5@101 o2 fok g1 cn", {"R:FokStpConflict"});
    r.step("B 5@100 o2 fok g1 cn", {"A#3 B 5@100 o2", "T 3>1 5@100 m t"});  // conflict outside the limit
}

TEST_CASE("FOK short wins over STP conflict: quantity excluding the group is checked first") {
    Rig r;
    r.run("S 5@100 o9");
    r.run("S 5@101 o1 g1");
    r.step("B 8@101 o2 fok g1 co", {"R:FokNotFillable"});
}

TEST_CASE("market FOK: fills or is rejected, honours the sweep limit") {
    SymbolSpec s = spec(1);
    s.max_sweep_levels = 2;
    Rig r({s});
    r.run("S 5@101 o1");
    r.step("BM 6 o2 fok", {"R:FokNotFillable"});
    r.step("BM 5 o2 fok", {"A#2 B 5@mkt o2", "T 2>1 5@101 m t"});
    r.run("S 1@101 o1");
    r.run("S 1@102 o1");
    r.run("S 1@103 o1");
    r.step("BM 3 o2 fok", {"R:FokNotFillable"});  // the third level is beyond max_sweep_levels
    r.step("BM 2 o2 fok", {"A#6 B 2@mkt o2", "T 6>3 1@101 m", "T 6>4 1@102 m t"});
}

TEST_CASE("FOK on an empty book") {
    Rig r;
    r.step("B 5@100 o1 fok", {"R:FokNotFillable"});
    r.step("SM 5 o1 fok", {"R:FokNotFillable"});
}
