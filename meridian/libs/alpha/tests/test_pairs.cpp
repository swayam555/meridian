// Pairs strategy on a simulated cointegrated pair: trades happen, the book ends flat, the ledger reconciles with the
// fills, runs are deterministic, and a parameter sweep is bit-identical for 1, 4 and 16 threads.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/pairs.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace bt = meridian::backtest;
namespace mt = meridian::testing;

namespace {
constexpr Ts kSec = 1'000'000'000;

struct Run {
    bt::BacktestResult res;
    Qty pos_y = 0, pos_x = 0;
    Cash cash = 0;
    std::int64_t fees = 0, entries = 0, round_trips = 0, stops = 0, fills_seen = 0;
    Qty lots = 0;
    double beta = 0.0;
};

Run run_pair(std::uint64_t seed, Ts horizon, double entry_z, int warmup = 120) {
    alpha::PairSimConfig sc;
    sc.seed = seed, sc.horizon = horizon;
    alpha::PairMarket m(sc);
    alpha::PairsConfig pc;
    pc.entry_z = entry_z, pc.warmup = warmup, pc.flatten_at = horizon - 60 * kSec;
    alpha::PairsStrategy strat(pc);
    auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
    bt::RunConfig rc;
    rc.seed = seed, rc.start = 5 * kSec, rc.end = horizon;
    rc.fees.taker_micro_per_lot = 0;
    Run r;
    r.res = bt::run_sim_multi(rc, m.sims(), m.engine(), {sc.sym_y, sc.sym_x}, strat, *lat);
    r.pos_y = strat.position(pc.y), r.pos_x = strat.position(pc.x), r.cash = strat.cash(), r.fees = strat.fees_micro();
    r.entries = strat.entries(), r.round_trips = strat.round_trips(), r.stops = strat.stops(), r.fills_seen = strat.fills_seen();
    r.lots = strat.lots_traded(), r.beta = strat.beta();
    return r;
}
}  // namespace

TEST_CASE("pairs: a cointegrated simulated pair trades, ends flat, and the ledger reconciles with the fills") {
    const Run r = run_pair(1, 1500 * kSec, 2.0);
    std::printf("pairs: entries %lld round trips %lld stops %lld fills %lld lots %lld final_pnl %.1f beta %.3f max_pos %lld\n",
                static_cast<long long>(r.entries), static_cast<long long>(r.round_trips), static_cast<long long>(r.stops),
                static_cast<long long>(r.fills_seen), static_cast<long long>(r.lots), r.res.final_pnl, r.beta,
                static_cast<long long>(r.res.max_abs_position));
    CHECK(r.entries >= 5);
    CHECK(r.round_trips >= 3);
    CHECK(r.res.orders_sent > 10);
    CHECK(r.pos_y == 0);  // flat at the end (the strategy flattens 60 s before the run ends)
    CHECK(r.pos_x == 0);
    // every fill the venue reports reached the strategy, and its lots equal the venue's
    CHECK(r.fills_seen == static_cast<std::int64_t>(r.res.fills.size()));
    Qty venue_lots = 0;
    for (const auto& f : r.res.fills) venue_lots += f.qty;
    CHECK(venue_lots == r.lots);
    std::int64_t venue_fees = 0;
    for (const auto& f : r.res.fills) venue_fees += f.fee;
    CHECK(venue_fees == r.fees);
    // flat book: equity = cash - fees; the venue's last equity sample is marked at `end`
    CHECK(qc::test::close(r.res.final_pnl, static_cast<double>(r.cash) - 1e-6 * static_cast<double>(r.fees), 1e-6));  // abs 1e-6: one double addition
    CHECK(r.res.max_abs_position <= 2 * 5 * 2);  // unit 5 lots of y, 8 of x, a few retry slices at most
    // the filter's hedge ratio is near the true 1.5 (the mids carry about a tick of quoting noise, which attenuates it)
    mt::soft_near("soft_pairs_beta", r.beta, 1.5, 0.1);
    CHECK(std::fabs(r.beta - 1.5) < 0.5);  // backstop 5x wider
    mt::soft_true("soft_pairs_profitable", r.res.final_pnl > 0.0, "PnL is reported, never asserted");
}

TEST_CASE("pairs: runs are deterministic, and different seeds differ") {
    const Run a = run_pair(2, 700 * kSec, 2.0, 60), b = run_pair(2, 700 * kSec, 2.0, 60), c = run_pair(3, 700 * kSec, 2.0, 60);
    CHECK(a.res.hash == b.res.hash);
    CHECK(a.res.fills.size() == b.res.fills.size());
    CHECK(a.res.equity == b.res.equity);
    CHECK(a.res.hash != c.res.hash);
}

TEST_CASE("pairs (parallel): a 4-config sweep is bit-identical for 1, 4 and 16 threads") {
    const double entries[4] = {1.5, 2.0, 2.5, 3.0};
    auto go = [&](unsigned threads) {
        return bt::sweep(4, threads, [&](std::int64_t i) { return run_pair(11, 500 * kSec, entries[i], 60).res; });
    };
    const auto r1 = go(1), r4 = go(4), r16 = go(16);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(r1[i].hash == r4[i].hash);
        CHECK(r1[i].hash == r16[i].hash);
        CHECK(r1[i].equity == r4[i].equity);
        CHECK(r1[i].equity == r16[i].equity);
    }
    CHECK(r1[0].hash != r1[3].hash);  // different thresholds really give different runs
}

TEST_CASE("pairs: configuration is validated") {
    alpha::PairsConfig c;
    c.entry_z = 0.4;  // below exit_z
    CHECK_THROWS_AS(alpha::PairsStrategy{c}, std::invalid_argument);
    c = {};
    c.stop_z = 1.0;
    CHECK_THROWS_AS(alpha::PairsStrategy{c}, std::invalid_argument);
    c = {};
    c.x = c.y;
    CHECK_THROWS_AS(alpha::PairsStrategy{c}, std::invalid_argument);
    alpha::PairSimConfig s;
    s.half_life_s = 0.0;
    CHECK_THROWS_AS(alpha::PairMarket{s}, std::invalid_argument);
    CHECK(alpha::make_pairs_strategy({}) != nullptr);
}
