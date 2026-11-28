// Features: exact values on a hand-built event stream, empty buckets, a cross-check against flow::OfiAccumulator on a
// simulated market, and the no-lookahead property (perturbing future events leaves earlier rows bit-identical).
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/features.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/flow/ofi.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace ex = meridian::exchange;
namespace mt = meridian::testing;

namespace {
ex::Event accepted(Ts ts, OrderId id, Side side, Px px, Qty qty) {
    ex::Event e;
    e.kind = ex::Event::Kind::Accepted, e.ts = ts, e.sym = 1, e.id = id, e.side = side, e.px = px, e.qty = qty, e.leaves = qty;
    return e;
}
ex::Event trade(Ts ts, OrderId taker, OrderId maker, Px px, Qty qty, Side taker_side, bool maker_done, bool taker_done) {
    ex::Event e;
    e.kind = ex::Event::Kind::Trade, e.ts = ts, e.sym = 1;
    e.trade.sym = 1, e.trade.taker = taker, e.trade.maker = maker, e.trade.px = px, e.trade.qty = qty;
    e.trade.taker_side = taker_side, e.trade.maker_done = maker_done, e.trade.taker_done = taker_done;
    return e;
}
ex::Event cancelled(Ts ts, OrderId id, ex::CancelReason why = ex::CancelReason::User) {
    ex::Event e;
    e.kind = ex::Event::Kind::Cancelled, e.ts = ts, e.sym = 1, e.id = id, e.cancel = why;
    return e;
}
ex::SymbolSpec spec() {
    ex::SymbolSpec s;
    s.id = 1;
    return s;
}

// Hand-built stream; the comments follow the book through the Cont-Kukanov-Stoikov formula.
std::vector<ex::Event> scripted() {
    return {
        accepted(10, 1, Side::Buy, 100, 10),        // bid 100 x 10
        accepted(20, 2, Side::Sell, 102, 8),        // ask 102 x 8: first two-sided quote (100/102, 10/8) at ts 20
        accepted(30, 3, Side::Buy, 101, 5),         // bid 101 x 5: e = +5 - 8 + 8 = 5 (the ask side cancels itself)
        accepted(40, 4, Side::Sell, 101, 3),        // marketable sell hits id 3 for 3 lots
        trade(40, 4, 3, 101, 3, Side::Sell, false, true),  // bid 101 x 2: e = +2 - 5 - 8 + 8 = -3
        accepted(50, 5, Side::Buy, 99, 7),          // bid 99 x 7 behind the best: no change at the touch, e = 0
        cancelled(110, 3),                          // bucket 1: bid 101 gone, best bid 100 x 10: e = -2
        accepted(130, 7, Side::Sell, 103, 4),       // ask 103 x 4 behind the touch: e = 0
        accepted(250, 8, Side::Buy, 98, 1),         // bucket 2: e = 0
    };
}
}  // namespace

TEST_CASE("features: hand-built event stream gives exact rows") {
    const auto rows = alpha::build_features(scripted(), spec(), 100);
    REQUIRE(rows.size() == 3);
    // all values are exact rational numbers of small integers; abs 1e-12 covers the double rounding of sqrt / division
    // bucket 0: last state 101/102 with 2 x 8 lots
    CHECK(qc::test::close(rows[0].ofi, 2.0, 1e-12));  // 5 - 3 + 0
    CHECK(qc::test::close(rows[0].imb, -0.6, 1e-12));
    CHECK(qc::test::close(rows[0].spread, 1.0, 1e-12));
    CHECK(qc::test::close(rows[0].microprice_dev, -0.3, 1e-12));  // (2*102 + 8*101)/10 - 101.5
    CHECK(rows[0].ret_1 == 0.0);
    CHECK(rows[0].ret_10 == 0.0);
    CHECK(rows[0].vol_10 == 0.0);
    // bucket 1: 100/102, 10 x 8 lots
    CHECK(qc::test::close(rows[1].ofi, -2.0, 1e-12));
    CHECK(qc::test::close(rows[1].imb, 2.0 / 18.0, 1e-12));
    CHECK(qc::test::close(rows[1].spread, 2.0, 1e-12));
    CHECK(qc::test::close(rows[1].microprice_dev, 2.0 / 18.0, 1e-12));  // imb * spread / 2
    CHECK(qc::test::close(rows[1].ret_1, -0.5, 1e-12));
    CHECK(qc::test::close(rows[1].ret_10, -0.5, 1e-12));
    CHECK(qc::test::close(rows[1].vol_10, std::sqrt(0.125), 1e-12));
    // bucket 2: same quotes
    CHECK(rows[2].ofi == 0.0);
    CHECK(qc::test::close(rows[2].ret_1, 0.0, 1e-12));
    CHECK(qc::test::close(rows[2].ret_10, -0.5, 1e-12));
    CHECK(qc::test::close(rows[2].vol_10, std::sqrt(0.25 / 3.0), 1e-12));
    // the full set also reports bucket ends and mids
    const auto fs = alpha::build_feature_set(scripted(), spec(), 100);
    CHECK(fs.end_ts == std::vector<Ts>{100, 200, 300});
    CHECK(fs.mid == std::vector<double>{101.5, 101.0, 101.0});
    CHECK(alpha::build_features({}, spec(), 100).empty());
    CHECK_THROWS_AS((void)alpha::build_features(scripted(), spec(), 0), std::invalid_argument);
    // events of another symbol are ignored
    auto other = scripted();
    for (auto& e : other) e.sym = 2, e.trade.sym = 2;
    CHECK(alpha::build_features(other, spec(), 100).empty());
}

TEST_CASE("features: FeatureBuilder carries state through empty buckets and ignores one-sided quotes") {
    alpha::FeatureBuilder fb(100);
    alpha::Quote q0{0, 100, 102, 10, 8}, q1{450, 100, 103, 6, 12};
    CHECK(fb.observe(alpha::Quote{0, kNoPx, 102, 0, 8}) == 0);  // one-sided: ignored
    CHECK(fb.observe(alpha::Quote{5, 100, 102, 0, 8}) == 0);    // zero bid size: ignored
    CHECK(fb.observe(q0) == 0);
    CHECK(fb.observe(q1) == 4);  // buckets 0..3 complete
    REQUIRE(fb.rows().size() == 4);
    for (const auto& r : fb.rows()) {
        CHECK(r.ofi == 0.0);
        CHECK(r.spread == 2.0);
    }
    CHECK(fb.finish() == 1);
    CHECK(fb.finish() == 0);
    REQUIRE(fb.rows().size() == 5);
    // q0 -> q1: bid same (+6 - 10), ask up (-12 not counted: 103 <= 102 false; + 8: 103 >= 102 true) => -4 + 8 = 4
    CHECK(qc::test::close(fb.rows()[4].ofi, 4.0, 1e-12));
    CHECK(fb.end_ts().back() == 500);
}

TEST_CASE("features: empty book sides and priceless (market) orders never enter the price arithmetic") {
    const std::vector<ex::Event> ev = {
        accepted(10, 1, Side::Buy, kNoPx, 4),   // market order into an empty book: no price, never rests
        cancelled(10, 1, ex::CancelReason::MarketNoLiquidity),
        accepted(20, 2, Side::Buy, 100, 10),    // bid only: no quote yet
        accepted(120, 3, Side::Sell, 102, 8),   // first two-sided quote, bucket 1
        cancelled(230, 3),                      // user cancel right after the accept (the order did rest): ask side empty in bucket 2: the last two-sided quote is carried
        accepted(240, 4, Side::Sell, kNoPx, 5), // market order against the one-sided book
        cancelled(240, 4, ex::CancelReason::IocRemainder),
        cancelled(320, 2),                      // both sides empty in bucket 3
        accepted(430, 5, Side::Buy, 99, 6),     // bid back, ask still empty
        accepted(450, 6, Side::Sell, 103, 2),   // two-sided again: 99/103
    };
    const auto fs = alpha::build_feature_set(ev, spec(), 100);
    REQUIRE(fs.rows.size() == 4);  // buckets 1..4; nothing before the first two-sided quote
    CHECK(fs.end_ts == std::vector<Ts>{200, 300, 400, 500});
    CHECK(fs.mid == std::vector<double>{101.0, 101.0, 101.0, 101.0});
    for (const auto& r : fs.rows)
        for (double v : r.as_vector()) CHECK(std::isfinite(v));
    for (int i = 0; i < 3; ++i) CHECK(fs.rows[static_cast<std::size_t>(i)].spread == 2.0);
    CHECK(fs.rows[1].ofi == 0.0);
    CHECK(fs.rows[2].ofi == 0.0);
    CHECK(fs.rows[3].spread == 4.0);
    // 100/102 (10 x 8) -> 99/103 (6 x 2): bid down gives -10, ask up gives +8
    CHECK(fs.rows[3].ofi == -2.0);
    // a stream that never has two sides yields no rows
    CHECK(alpha::build_features({ev[0], ev[1], ev[2]}, spec(), 100).empty());
}

TEST_CASE("features: total OFI equals flow::OfiAccumulator on a simulated market") {
    ex::Engine eng(ex::EngineConfig{1u << 15});
    flow::SimConfig sc;
    sc.seed = 4, sc.horizon = 120'000'000'000, sc.sym = flow::sim_symbol(1, 10'000);
    flow::MarketSim sim(sc, eng);
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    ex::VectorSink sink;
    flow::OfiAccumulator ofi(1, eng, 1'000'000'000);
    sim.add_sink(&sink);
    sim.add_sink(&ofi);
    sim.run_until(sc.horizon);
    const auto fs = alpha::build_feature_set(sink.events, sc.sym, 1'000'000'000);
    const auto samples = ofi.samples();
    REQUIRE(fs.rows.size() > 100);
    REQUIRE(samples.size() > 100);
    // OfiAccumulator reads the engine's book at every command boundary; the builder rebuilds the book from events. The
    // OFI of every finished bucket must agree exactly (integer lot counts): this validates the event-to-book logic.
    // The accumulator drops the unfinished last bucket, so it has one sample fewer.
    REQUIRE(fs.rows.size() >= samples.size());
    std::size_t bad = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto j = static_cast<std::size_t>(samples[i].t1 / 1'000'000'000) - static_cast<std::size_t>(fs.end_ts[0] / 1'000'000'000);
        if (fs.end_ts[j] != samples[i].t1 || fs.rows[j].ofi != samples[i].ofi) ++bad;
    }
    std::printf("features vs OfiAccumulator: rows %zu / samples %zu, mismatching buckets %zu\n", fs.rows.size(), samples.size(), bad);
    CHECK(bad == 0);
}

TEST_CASE("features: no look-ahead. Rows before time B are bit-identical when events from B on are perturbed or cut") {
    ex::Engine eng(ex::EngineConfig{1u << 15});
    flow::SimConfig sc;
    sc.seed = 5, sc.horizon = 120'000'000'000, sc.sym = flow::sim_symbol(1, 10'000);
    flow::MarketSim sim(sc, eng);
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    ex::VectorSink sink;
    sim.add_sink(&sink);
    sim.run_until(sc.horizon);
    const Ts bucket = 1'000'000'000, B = 60 * bucket;
    const auto full = alpha::build_feature_set(sink.events, sc.sym, bucket);

    std::vector<ex::Event> prefix, perturbed;
    auto rng = core::make_stream(1, 0, core::RngPurpose::TestData);
    for (const auto& e : sink.events) {
        if (e.ts < B) {
            prefix.push_back(e), perturbed.push_back(e);
        } else {  // future events: random corruption of price / size / kind, and random drops
            ex::Event m = e;
            const auto r = rng.uniform_int(0, 5);
            if (r == 0) continue;
            if (r == 1 && m.px != kNoPx) m.px += rng.uniform_int(-20, 20);  // market orders carry no price (kNoPx)
            if (r == 2) m.qty += rng.uniform_int(1, 50), m.leaves += rng.uniform_int(0, 50);
            if (r == 3) m.kind = ex::Event::Kind::Cancelled;
            if (r == 4) m.trade.qty += rng.uniform_int(1, 9);
            perturbed.push_back(m);
        }
    }
    const auto a = alpha::build_feature_set(prefix, sc.sym, bucket), b = alpha::build_feature_set(perturbed, sc.sym, bucket);
    const std::size_t n = a.rows.size();
    REQUIRE(n >= 50);
    REQUIRE(b.rows.size() >= n);
    REQUIRE(full.rows.size() >= n);
    for (std::size_t i = 0; i < n; ++i) {
        CHECK(std::memcmp(&a.rows[i], &full.rows[i], sizeof(alpha::FeatureRow)) == 0);
        CHECK(std::memcmp(&a.rows[i], &b.rows[i], sizeof(alpha::FeatureRow)) == 0);
        CHECK(a.end_ts[i] == full.end_ts[i]);
        CHECK(a.mid[i] == b.mid[i]);
    }
    CHECK(a.end_ts.back() <= B);
    // the perturbation did change the later rows (the test would be vacuous otherwise)
    bool differs = false;
    for (std::size_t i = n; i < std::min(full.rows.size(), b.rows.size()) && !differs; ++i)
        differs = std::memcmp(&full.rows[i], &b.rows[i], sizeof(alpha::FeatureRow)) != 0;
    CHECK(differs);
}
