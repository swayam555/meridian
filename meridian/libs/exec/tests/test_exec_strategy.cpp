// Execution strategies on SimVenue: every algorithm completes the parent order to the lot, IS is computed, and the
// run is deterministic.
#include <qc/test.hpp>

#include <numeric>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/exec/exec_strategy.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;
using meridian::exec::ExecConfig;
using meridian::exec::ExecStrategy;

namespace {
constexpr Ts kSec = 1'000'000'000;

struct Result {
    bt::BacktestResult r;
    Qty filled = 0;
    std::vector<Qty> slices;
    exec::IsBreakdown is{};
    Px decision = kNoPx, arrival = kNoPx;
};

Result run(ExecConfig c, std::uint64_t seed) {
    ex::Engine eng({1u << 15});
    flow::SimConfig sc;
    sc.seed = seed, sc.horizon = 100 * kSec, sc.sym = flow::sim_symbol();
    flow::MarketSim sim(sc, eng);
    for (std::uint32_t i = 1; i <= 3; ++i)
        sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    bt::RunConfig cfg;
    cfg.seed = seed, cfg.start = 10 * kSec, cfg.end = 90 * kSec;
    c.start = 20 * kSec, c.end = 60 * kSec;
    ExecStrategy strat(c, 1);
    const auto lat = bt::constant_latency(100'000, 50'000, 50'000);
    Result out;
    out.r = bt::run_sim(cfg, sim, eng, 1, strat, *lat);
    out.filled = strat.filled(), out.slices = strat.slice_targets();
    out.is = strat.shortfall(), out.decision = strat.decision_px(), out.arrival = strat.arrival_px();
    return out;
}

ExecConfig base(ExecConfig::Algo a, Side s = Side::Buy) {
    ExecConfig c;
    c.algo = a, c.side = s, c.qty = 40, c.slices = 10;
    c.pov.rate = 0.25, c.pov.min_child = 1;
    return c;
}
}  // namespace

TEST_CASE("exec strategy: every algorithm completes the parent order to the lot when cross_at_end") {
    const ExecConfig::Algo algos[] = {ExecConfig::Algo::Twap, ExecConfig::Algo::Vwap, ExecConfig::Algo::Pov, ExecConfig::Algo::Ac, ExecConfig::Algo::Ow};
    for (ExecConfig::Algo a : algos)
        for (Side s : {Side::Buy, Side::Sell}) {
            ExecConfig c = base(a, s);
            if (a == ExecConfig::Algo::Vwap) c.volume_profile = {1, 2, 3, 4, 5, 5, 4, 3, 2, 1};
            if (a == ExecConfig::Algo::Ac) c.ac_lambda = 50.0;
            const Result r = run(c, 4242);
            INFO("algo " << static_cast<int>(a) << " side " << static_cast<int>(s));
            CHECK(r.filled == 40);
            CHECK(r.r.rejects == 0);
            CHECK(r.r.max_abs_position == 40);
            if (a != ExecConfig::Algo::Pov) {
                CHECK(std::accumulate(r.slices.begin(), r.slices.end(), Qty{0}) == 40);
            }
            // IS identity on the real fills
            const double paper = static_cast<double>(r.filled);
            CHECK(paper == 40.0);
            CHECK(r.is.total == ((r.is.delay + r.is.impact_timing) + r.is.opportunity) + r.is.fees);
            CHECK(r.is.opportunity == 0.0);  // fully filled
            CHECK(r.decision != kNoPx);
        }
}

TEST_CASE("exec strategy: schedule shapes (TWAP equal, VWAP profile, OW U-shape, AC front-loaded)") {
    ExecConfig c = base(ExecConfig::Algo::Twap);
    c.qty = 100;
    const Result tw = run(c, 5);
    for (Qty q : tw.slices) CHECK(q == 10);
    c.algo = ExecConfig::Algo::Vwap, c.volume_profile = {1, 1, 1, 1, 1, 1, 1, 1, 1, 11};
    const Result vw = run(c, 5);
    CHECK(vw.slices.back() == 55);  // 11 / 20 of 100
    c.algo = ExecConfig::Algo::Ow, c.volume_profile.clear();
    const Result ow = run(c, 5);
    CHECK(ow.slices.front() > ow.slices[4]);
    CHECK(ow.slices.back() > ow.slices[4]);
    CHECK(ow.slices.front() == ow.slices.back());
    c.algo = ExecConfig::Algo::Ac, c.ac_lambda = 200.0;
    const Result ac = run(c, 5);
    CHECK(ac.slices.front() > ac.slices.back());
    for (std::size_t k = 1; k < ac.slices.size(); ++k) CHECK(ac.slices[k] <= ac.slices[k - 1]);
}

TEST_CASE("exec strategy: passive limit children complete by crossing at the end; without crossing they may not") {
    ExecConfig c = base(ExecConfig::Algo::Twap);
    c.limit_offset_ticks = 1;
    const Result r = run(c, 77);
    CHECK(r.filled == 40);
    c.cross_at_end = false;
    const Result n = run(c, 77);
    CHECK(n.filled <= 40);
    CHECK(n.r.rejects == 0);
}

TEST_CASE("exec strategy: deterministic, bad configs throw") {
    const ExecConfig c = base(ExecConfig::Algo::Pov);
    const Result a = run(c, 9), b = run(c, 9), d = run(c, 10);
    CHECK(a.r.hash == b.r.hash);
    CHECK(a.r.hash != d.r.hash);
    ExecConfig bad = base(ExecConfig::Algo::Twap);
    bad.qty = 0;
    bad.end = 2, bad.start = 1;
    CHECK_THROWS_AS(ExecStrategy(bad, 1), std::invalid_argument);
    bad.qty = 5, bad.end = 1, bad.start = 2;
    CHECK_THROWS_AS(ExecStrategy(bad, 1), std::invalid_argument);
    ExecConfig prof = base(ExecConfig::Algo::Vwap);
    prof.start = 0, prof.end = kSec, prof.volume_profile = {1.0, 2.0};
    CHECK_THROWS_AS(ExecStrategy(prof, 1), std::invalid_argument);
}
