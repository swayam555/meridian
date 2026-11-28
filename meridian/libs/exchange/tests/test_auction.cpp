// WP-07 rules 10-11 (auction execution), derived by hand from ARCHITECTURE 6.4 before the implementation, plus D-2:
// a brute-force uncross written here from the rule text, against both engines.
#include <algorithm>
#include <cstdlib>

#include "meridian/core/rng_purpose.hpp"
#include "scenario_util.hpp"

using namespace scn;

TEST_CASE("opening auction: indicative feed, single price, market orders first, residual rests") {
    Rig r;
    r.step("PH 2", {"PH2"});
    r.step("B 10@101 o1", {"A#1 B 10@101 o1", "I none"});
    r.step("S 6@99 o2", {"A#2 S 6@99 o2", "I 101 p6 i4B"});
    r.step("BM 3 o3", {"A#3 B 3@mkt o3", "I 101 p6 i7B"});
    r.step("S 9@100 o4", {"A#4 S 9@100 o4", "I 100 p13 i2S"});
    r.book("10@101", "6@99,9@100");  // crossed, nothing matched
    CHECK(r.eng.book(1).phase() == Phase::OpeningAuction);
    r.step("PH 3", {"U 100 p13 i2S", "T 3>2 3@100 t auc", "T 1>2 3@100 m auc", "T 1>4 7@100 t auc", "PH3"});
    r.book("-", "2@100");
    CHECK(r.eng.book(1).last_trade_px() == 100);
}

TEST_CASE("AtOpen remainders are cancelled; PreOpen to OpeningAuction does nothing") {
    Rig r;
    r.step("PH 1", {"PH1"});
    r.step("B 10@100 atopen o1", {"A#1 B 10@100 o1", "I none"});
    r.step("S 4@100 o2", {"A#2 S 4@100 o2", "I 100 p4 i6B"});
    r.step("PH 2", {"PH2"});
    r.step("PH 3", {"U 100 p4 i6B", "T 1>2 4@100 m auc", "C#1 6 AuctionUnfilled", "PH3"});
    r.book("-", "-");
}

TEST_CASE("unfilled market orders are cancelled AuctionUnfilled") {
    Rig r;
    r.run("PH 2");
    r.step("BM 10 o1", {"A#1 B 10@mkt o1", "I none"});
    r.step("S 4@100 o2", {"A#2 S 4@100 o2", "I 100 p4 i6B"});
    r.step("PH 3", {"U 100 p4 i6B", "T 1>2 4@100 m auc", "C#1 6 AuctionUnfilled", "PH3"});
}

TEST_CASE("closing auction to Closed: AtClose trades, everything left expires") {
    Rig r;
    r.run("B 5@95 o1");
    r.run("S 5@105 o2");
    r.step("PH 4", {"PH4"});
    r.step("PH 5", {"PH5"});
    r.step("B 3@105 atclose o3", {"A#3 B 3@105 o3", "I 105 p3 i2S"});
    r.step("PH 0", {"U 105 p3 i2S", "T 3>2 3@105 t auc", "C#1 5 Expired", "C#2 2 Expired", "PH0"});
    r.book("-", "-");
}

TEST_CASE("time priority within a price on both sides; only marginal orders are left") {
    Rig r;
    r.run("PH 2");
    r.run("B 4@100 o1");
    r.run("B 4@100 o2");
    r.run("S 3@100 o3");
    r.run("S 3@100 o4");
    r.step("PH 3", {"U 100 p6 i2B", "T 1>3 3@100 m auc", "T 1>4 1@100 t auc", "T 2>4 2@100 m auc", "PH3"});
    r.book("2@100", "-");
}

TEST_CASE("icebergs take part with their full quantity, slice by slice") {
    Rig r;
    r.run("PH 2");
    r.run("S 20@100 d5 o1");
    r.run("S 5@100 o2");
    r.step("B 18@100 o3", {"A#3 B 18@100 o3", "I 100 p18 i7S"});
    r.step("PH 3", {"U 100 p18 i7S", "T 3>1 5@100 auc", "IR#1 5@100", "T 3>2 5@100 m auc", "T 3>1 5@100 auc", "IR#1 5@100",
                    "T 3>1 3@100 t auc", "PH3"});
    r.book("-", "2@100");
    CHECK(r.eng.order(1)->leaves == 7);
    CHECK(r.eng.order(1)->display == 2);
    CHECK(r.eng.order(1)->hidden == 5);
}

TEST_CASE("self trade prevention does not apply in an auction") {
    Rig r;
    r.run("PH 2");
    r.run("B 5@100 o1 g1 cn");
    r.run("S 5@100 o1 g1 cn");
    r.step("PH 3", {"U 100 p5 i0", "T 1>2 5@100 m t auc", "PH3"});
}

TEST_CASE("no cross: no Uncross event, only the cleanup") {
    Rig r;
    r.run("PH 2");
    r.run("B 5@99 atopen o1");
    r.run("S 5@101 o2");
    r.step("PH 3", {"C#1 5 AuctionUnfilled", "PH3"});
    r.book("-", "5@101");
}

TEST_CASE("cancel and modify in an auction update the indication and never match") {
    Rig r;
    r.run("PH 2");
    r.run("B 5@100 o1");
    r.run("S 5@102 o2");
    r.step("M o2 #2 5@99", {"P#2 5@99", "I 100 p5 i0"});
    r.step("M o1 #1 3@100", {"P#1 3@100", "I 99 p3 i2S"});
    r.step("X o1 #1", {"C#1 3 User", "I none"});
    r.step("X o1 #1", {"R:UnknownOrder#1"});
}

TEST_CASE("phase restrictions: IOC / FOK / AtOpen / AtClose; Closed and Halted take cancels only") {
    Rig r;
    r.run("B 5@100 o1");
    r.step("B 1@100 atopen o1", {"R:WrongPhase"});
    r.step("B 1@100 atclose o1", {"R:WrongPhase"});
    r.run("PH 2");
    r.step("B 1@100 ioc o1", {"R:WrongPhase"});
    r.step("B 1@100 fok o1", {"R:WrongPhase"});
    r.step("B 1@100 atclose o1", {"R:WrongPhase"});
    r.run("PH 6");
    r.step("B 1@100 o1", {"R:WrongPhase"});
    r.step("M o1 #1 3@100", {"R:WrongPhase#1"});
    r.step("M o1 #1 0@100", {"C#1 5 User"});
}

TEST_CASE("any return to Continuous uncrosses first, so the continuous book is never crossed") {
    Rig r;
    r.run("PH 1");
    r.run("B 5@101 o1");
    r.run("S 5@99 o2");
    r.run("PH 6");  // halt straight out of PreOpen: nothing executes
    // two candidates, V=5 and imbalance 0 at both; ref_px = 100 is equidistant -> lower
    r.step("PH 3", {"U 99 p5 i0", "T 1>2 5@99 m t auc", "PH3"});
    r.book("-", "-");
}

TEST_CASE("stops are evaluated after the uncross prints") {
    Rig r;
    r.run("PH 2");
    r.step("BS 1 ^100 o9", {"A#1 B 1@mkt o9"});  // stops add no auction interest: no indication
    r.run("S 5@100 o1");
    r.run("B 3@100 o2");
    r.step("PH 3", {"U 100 p3 i2S", "T 3>2 3@100 t auc", "PH3", "ST#1 1@mkt", "T 1>2 1@100 t"});
}

// ---- D-2: brute force -----------------------------------------------------------------------------------------
namespace {
struct BO {
    OrderId id;
    bool buy, mkt;
    Px px;
    Qty qty;
};
struct BT {
    OrderId b, s;
    Qty q;
};
// Rule 11 word for word: every price of the range that holds a limit order; max V, min |D-S|, pressure, ref, lower.
Px brute(const std::vector<BO>& v, Px lo, Px hi, Px ref, Qty& paired, std::vector<BT>& trades) {
    struct C {
        Px p;
        Qty d, s;
    };
    std::vector<C> c;
    Qty best_any = 0;
    for (Px p = lo; p <= hi; ++p) {
        Qty d = 0, s = 0;
        bool resting = false;
        for (const BO& o : v) {
            if (!o.mkt && o.px == p) resting = true;
            if (o.buy && (o.mkt || o.px >= p)) d += o.qty;
            if (!o.buy && (o.mkt || o.px <= p)) s += o.qty;
        }
        best_any = std::max(best_any, std::min(d, s));
        if (resting) c.push_back({p, d, s});
    }
    Qty V = 0;
    for (const C& x : c) V = std::max(V, std::min(x.d, x.s));
    paired = V;
    if (V == 0) return kNoPx;
    CHECK(V == best_any);  // no price without a resting order does better
    Qty imb = std::numeric_limits<Qty>::max();
    for (const C& x : c)
        if (std::min(x.d, x.s) == V) imb = std::min(imb, std::abs(x.d - x.s));
    std::vector<C> t;
    for (const C& x : c)
        if (std::min(x.d, x.s) == V && std::abs(x.d - x.s) == imb) t.push_back(x);
    bool up = true, down = true;
    for (const C& x : t) up = up && x.d > x.s, down = down && x.d < x.s;
    Px best = t.front().p;
    if (up) best = t.back().p;
    else if (!down)
        for (const C& x : t)
            if (std::abs(x.p - ref) < std::abs(best - ref)) best = x.p;
    std::vector<BO> b, s;
    for (const BO& o : v)
        if (o.mkt || (o.buy ? o.px >= best : o.px <= best)) (o.buy ? b : s).push_back(o);
    auto prio = [](const BO& x, const BO& y) {
        if (x.mkt != y.mkt) return x.mkt;
        if (!x.mkt && x.px != y.px) return x.buy ? x.px > y.px : x.px < y.px;
        return x.id < y.id;
    };
    std::sort(b.begin(), b.end(), prio);
    std::sort(s.begin(), s.end(), prio);
    std::size_t i = 0, j = 0;
    for (Qty left = V; left > 0;) {
        const Qty q = std::min({b[i].qty, s[j].qty, left});
        trades.push_back({b[i].id, s[j].id, q});
        b[i].qty -= q, s[j].qty -= q, left -= q;
        if (b[i].qty == 0) ++i;
        if (s[j].qty == 0) ++j;
    }
    return best;
}

template <class E>
void check_book(E& e, const std::vector<Command>& cmds, Px want_px, Qty want_v, const std::vector<BT>& want) {
    VectorSink s;
    Command ph;
    ph.kind = Command::Kind::Phase;
    ph.p = {1, Phase::OpeningAuction};
    e.submit(ph, s);
    for (const Command& c : cmds) e.submit(c, s);
    VectorSink u;
    ph.p.phase = Phase::Continuous;
    e.submit(ph, u);
    std::size_t k = 0;
    Px px = kNoPx;
    Qty v = 0;
    for (const Event& ev : u.events) {
        if (ev.kind == Event::Kind::Uncross) px = ev.ind_px, v = ev.paired;
        if (ev.kind != Event::Kind::Trade) continue;
        REQUIRE(k < want.size());
        REQUIRE(ev.trade.auction);
        REQUIRE(ev.trade.px == want_px);
        REQUIRE(ev.trade.taker == want[k].b);
        REQUIRE(ev.trade.maker == want[k].s);
        REQUIRE(ev.trade.qty == want[k].q);
        ++k;
    }
    REQUIRE(k == want.size());
    REQUIRE(px == want_px);
    REQUIRE(v == want_v);
}
}  // namespace

TEST_CASE("D-2: 2000 random call books, brute-force uncross == both engines (price, volume, fills)") {
    auto rng = core::make_stream(2024, 1, core::RngPurpose::TestData);
    int crossed = 0;
    for (int trial = 0; trial < 2000; ++trial) {
        const Px width = trial % 3 == 0 ? 2 : trial % 3 == 1 ? 8 : 40;
        SymbolSpec sp = spec(1, 1, 120);
        sp.ref_px = 100 + rng.uniform_int(-width, width);
        const int n = static_cast<int>(rng.uniform_int(0, 24));
        std::vector<BO> orders;
        std::vector<Command> cmds;
        for (int i = 0; i < n; ++i) {
            const bool buy = rng.uniform_int(0, 1) == 0, mkt = rng.uniform_int(0, 9) == 0;
            const Px px = 100 + rng.uniform_int(-width / 2, width / 2);
            const Qty q = trial % 2 == 0 ? rng.uniform_int(1, 4) * 5 : rng.uniform_int(1, 30);  // round lots make ties
            orders.push_back({static_cast<OrderId>(i + 1), buy, mkt, mkt ? kNoPx : px, q});
            const std::string line = std::string(buy ? "B" : "S") + (mkt ? "M " : " ") + std::to_string(q) +
                                     (mkt ? "" : "@" + std::to_string(px));
            cmds.push_back(parse(line, i));
        }
        Qty v = 0;
        std::vector<BT> trades;
        const Px p = brute(orders, sp.min_px, sp.max_px, sp.ref_px, v, trades);
        crossed += p != kNoPx;
        Engine e({64});
        ReferenceEngine ref({64});
        e.add_symbol(sp);
        ref.add_symbol(sp);
        check_book(e, cmds, p, v, trades);
        check_book(ref, cmds, p, v, trades);
        REQUIRE(e.state_hash() == ref.state_hash());
        REQUIRE(check_invariants(e, 1).ok);
    }
    CHECK(crossed > 1000);
}
