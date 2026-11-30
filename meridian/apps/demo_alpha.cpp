// Act 8 (DEMO H8): a planted cointegrated pair, an OFI / microprice ML signal and pure-noise controls, each with the
// deflated Sharpe ratio and PBO. Every overfitting statistic is a mean over seeds, never a single draw.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include <qc/csv.hpp>
#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "demo_acts.hpp"
#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/alpha/pairs.hpp"
#include "meridian/alpha/signal_strategy.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"
#include "meridian/flow/agents.hpp"

namespace meridian::demo {
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;
constexpr int kPartitions = 16;

struct GridStats {
    double best_sr = 0, dsr = 0, pbo = 0, best_pnl = 0;
};
GridStats grid_stats(const numerics::Mat& perf, int S) {
    const int T = perf.rows, N = perf.cols;
    qc::RunningStats srs;
    eval::SrStats best{-1e300, 0, 3, T};
    int arg = 0;
    std::vector<double> col(static_cast<std::size_t>(T));
    for (int j = 0; j < N; ++j) {
        for (int t = 0; t < T; ++t) col[static_cast<std::size_t>(t)] = perf(t, j);
        const auto st = eval::sharpe_stats(col);
        srs.add(st.sr);
        if (st.sr > best.sr) best = st, arg = j;
    }
    GridStats g;
    g.best_sr = best.sr;
    g.dsr = eval::dsr(best.sr, best.n, best.skew, best.kurt, N, srs.variance());
    g.pbo = eval::pbo_cscv(perf, S).pbo;
    for (int t = 0; t < T; ++t) g.best_pnl += perf(t, arg);
    return g;
}
void put(numerics::Mat& perf, int j, const bt::BacktestResult& r) {
    for (int t = 0; t < perf.rows; ++t)
        perf(t, j) = r.equity[static_cast<std::size_t>(t) + 1].second - r.equity[static_cast<std::size_t>(t)].second;
}

struct PairsOut {
    double eg_stat = 0, eg_crit = 0, half_life = 0;
    int rank = 0;
    GridStats g;
};
PairsOut pairs_seed(std::uint64_t seed, std::int64_t secs) {
    alpha::PairSimConfig sc;
    sc.seed = seed, sc.horizon = secs * kSec;
    PairsOut o;
    {
        std::vector<double> y, x;
        alpha::PairMarket m(sc);
        for (std::int64_t t = 30; t <= secs; ++t) {
            m.sim_y().run_until(t * kSec), m.sim_x().run_until(t * kSec);
            const auto by = m.engine().book(sc.sym_y), bx = m.engine().book(sc.sym_x);
            if (by.best_bid() == kNoPx || by.best_ask() == kNoPx || bx.best_bid() == kNoPx || bx.best_ask() == kNoPx) continue;
            y.push_back(0.5 * static_cast<double>(by.best_bid() + by.best_ask()));
            x.push_back(0.5 * static_cast<double>(bx.best_bid() + bx.best_ask()));
        }
        const auto eg = alpha::engle_granger(y, x);
        numerics::Mat Y(static_cast<int>(y.size()), 2);
        for (std::size_t i = 0; i < y.size(); ++i) Y(static_cast<int>(i), 0) = y[i], Y(static_cast<int>(i), 1) = x[i];
        o.eg_stat = eg.resid_adf.stat, o.eg_crit = eg.crit5, o.rank = alpha::johansen(Y, 1, alpha::Trend::Const).rank5;
        const auto ou = alpha::ou_fit(eg.resid, 1.0);
        o.half_life = ou.ok ? ou.half_life : 0.0;
    }
    numerics::Mat perf;
    int j = 0;
    for (double entry : {1.5, 2.0, 2.5})
        for (double exit : {0.0, 0.5, 1.0})
            for (double delta : {1e-5, 1e-4, 1e-3}) {
                alpha::PairMarket m(sc);
                alpha::PairsConfig pc;
                pc.entry_z = entry, pc.exit_z = exit, pc.stop_z = 4.0, pc.kalman_delta = delta;
                pc.flatten_at = sc.horizon - 60 * kSec;
                alpha::PairsStrategy strat(pc);
                auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
                bt::RunConfig rc;
                rc.seed = seed, rc.start = 5 * kSec, rc.end = sc.horizon, rc.equity_sample_ns = 10 * kSec;
                const auto r = bt::run_sim_multi(rc, m.sims(), m.engine(), {sc.sym_y, sc.sym_x}, strat, *lat);
                if (j == 0) perf = numerics::Mat(static_cast<int>(r.equity.size()) - 1, 27);
                put(perf, j++, r);
            }
    o.g = grid_stats(perf, kPartitions);
    return o;
}

struct MlOut {
    double auc[3] = {0, 0, 0}, shuffled[3] = {0, 0, 0};
    GridStats g;
};
void add_crowd(flow::MarketSim& sim) {  // as mer_signal
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(10, flow::NoiseTakerConfig{0.3, 1, 3, 0.5, 1.0, 0.5}));
}
MlOut ml_seed(std::uint64_t seed, Ts train_h, Ts test_h) {
    constexpr int kH = 10;
    exchange::Engine eng(exchange::EngineConfig{1u << 15});
    flow::SimConfig sc;
    sc.seed = seed * 2, sc.horizon = train_h, sc.sym = flow::sim_symbol(1, 10'000);
    flow::MarketSim sim(sc, eng);
    add_crowd(sim);
    exchange::VectorSink sink;
    sim.add_sink(&sink);
    sim.run_until(train_h);
    const auto fs = alpha::build_feature_set(sink.events, sc.sym, kSec);
    double ss = 0.0;
    for (std::size_t t = kH; t < fs.mid.size(); ++t) ss += std::pow(fs.mid[t] - fs.mid[t - kH], 2);
    const double barrier = std::max(1.0, std::sqrt(ss / static_cast<double>(fs.mid.size() - kH)));
    const auto ts = alpha::make_training_set(fs, barrier, kH);
    auto shuffled = ts;  // control: the same features against permuted labels
    auto rng = core::make_stream(seed, 99, core::RngPurpose::MlShuffle);
    for (std::size_t i = shuffled.y.size(); i > 1; --i)
        std::swap(shuffled.y[i - 1], shuffled.y[static_cast<std::size_t>(rng.uniform_int(0, static_cast<std::int64_t>(i) - 1))]);

    const double thr[4] = {0.02, 0.05, 0.08, 0.12};
    std::vector<alpha::SignalConfig> cfg(12);
    for (int i = 0; i < 12; ++i) {
        auto& c = cfg[static_cast<std::size_t>(i)];
        c.model = static_cast<alpha::SignalConfig::Model>(i / 4);
        c.threshold = thr[i % 4], c.horizon_events = kH, c.bucket = kSec, c.gbt.n_trees = 60, c.gbt.max_depth = 3;
        c.gbt.min_child = 30, c.gbt.eta = 0.1;
    }
    MlOut o;
    std::shared_ptr<const alpha::SignalModel> models[3];
    for (int m = 0; m < 3; ++m) {
        const auto& mc = cfg[static_cast<std::size_t>(4 * m)];
        models[m] = alpha::train_signal_model(ts, mc);
        o.auc[m] = alpha::purged_cv_auc(ts, mc, 5, 0.01);
        o.shuffled[m] = alpha::purged_cv_auc(shuffled, mc, 5, 0.01);
    }
    numerics::Mat perf;
    for (int i = 0; i < 12; ++i) {
        exchange::Engine e(exchange::EngineConfig{1u << 15});
        flow::SimConfig tc = sc;
        tc.seed = seed * 2 + 1, tc.horizon = test_h;
        flow::MarketSim s(tc, e);
        add_crowd(s);
        auto strat = alpha::make_signal_strategy(cfg[static_cast<std::size_t>(i)], 1, models[i / 4]);
        auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
        bt::RunConfig rc;
        rc.seed = seed, rc.start = 0, rc.end = test_h, rc.equity_sample_ns = 10 * kSec;
        const auto r = bt::run_sim(rc, s, e, 1, *strat, *lat);
        if (i == 0) perf = numerics::Mat(static_cast<int>(r.equity.size()) - 1, 12);
        put(perf, i, r);
    }
    o.g = grid_stats(perf, kPartitions);
    return o;
}

GridStats noise_seed(std::uint64_t seed, int T) {
    auto rng = core::make_stream(seed, 7, core::RngPurpose::TestData);
    numerics::Mat perf(T, 50);
    for (int j = 0; j < 50; ++j)
        for (int t = 0; t < T; ++t) perf(t, j) = rng.normal();
    return grid_stats(perf, kPartitions);
}
std::string pm(const qc::RunningStats& s) {
    char b[48];
    std::snprintf(b, sizeof b, "%.3f +- %.3f", s.mean(), s.se());
    return b;
}
}  // namespace

ActResult act_alpha(const Ctx& c) {
    banner("act 8: alpha");
    ActResult out;
    core::StateHasher h;
    const int seeds = static_cast<int>(c.size(11, 3, 2));
    const std::int64_t secs = c.size(3600, 1200, 900);
    const int noise_seeds = static_cast<int>(c.size(20, 5, 2));
    std::vector<PairsOut> pairs(static_cast<std::size_t>(seeds));
    std::vector<MlOut> ml(static_cast<std::size_t>(seeds));
    std::vector<GridStats> noise(static_cast<std::size_t>(noise_seeds));
    qc::parallel_blocks(seeds, c.threads, [&](std::int64_t i) {
        pairs[static_cast<std::size_t>(i)] = pairs_seed(1 + static_cast<std::uint64_t>(i), secs);
    });
    qc::parallel_blocks(seeds, c.threads, [&](std::int64_t i) {
        ml[static_cast<std::size_t>(i)] = ml_seed(1 + static_cast<std::uint64_t>(i), secs * kSec, secs * kSec);
    });
    qc::parallel_blocks(noise_seeds, c.threads, [&](std::int64_t i) {
        noise[static_cast<std::size_t>(i)] = noise_seed(1 + static_cast<std::uint64_t>(i), 360);
    });

    qc::CsvWriter csv(out_path(c, "h8_alpha.csv"),
                      {"study", "seed", "best_sr_per_sample", "dsr", "pbo", "best_pnl", "eg_stat", "auc_logistic", "auc_ridge",
                       "auc_gbt", "auc_logistic_shuffled", "auc_ridge_shuffled", "auc_gbt_shuffled"});
    qc::RunningStats psr, pdsr, ppbo, ppnl, auc[3], shuf[3], mdsr, mpbo, mpnl, msr, ndsr, npbo;
    int detected = 0, rank1 = 0;
    for (int i = 0; i < seeds; ++i) {
        const auto& p = pairs[static_cast<std::size_t>(i)];
        const auto& m = ml[static_cast<std::size_t>(i)];
        psr.add(p.g.best_sr), pdsr.add(p.g.dsr), ppbo.add(p.g.pbo), ppnl.add(p.g.best_pnl);
        detected += p.eg_stat < p.eg_crit, rank1 += p.rank >= 1;
        for (int k = 0; k < 3; ++k) auc[k].add(m.auc[k]), shuf[k].add(m.shuffled[k]);
        mdsr.add(m.g.dsr), mpbo.add(m.g.pbo), mpnl.add(m.g.best_pnl), msr.add(m.g.best_sr);
        csv.row({std::string("pairs"), std::int64_t{i + 1}, p.g.best_sr, p.g.dsr, p.g.pbo, p.g.best_pnl, p.eg_stat, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0});
        csv.row({std::string("ml_signal"), std::int64_t{i + 1}, m.g.best_sr, m.g.dsr, m.g.pbo, m.g.best_pnl, 0.0, m.auc[0], m.auc[1], m.auc[2],
                 m.shuffled[0], m.shuffled[1], m.shuffled[2]});
        for (double v : {p.eg_stat, p.g.best_sr, p.g.dsr, p.g.pbo, m.g.best_sr, m.g.dsr, m.g.pbo, m.auc[0], m.auc[2], m.shuffled[2]}) h.f64(v);
    }
    for (int i = 0; i < noise_seeds; ++i) {
        const auto& n = noise[static_cast<std::size_t>(i)];
        ndsr.add(n.dsr), npbo.add(n.pbo);
        csv.row({std::string("noise_control"), std::int64_t{i + 1}, n.best_sr, n.dsr, n.pbo, n.best_pnl, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0});
        h.f64(n.dsr), h.f64(n.pbo);
    }
    std::printf("planted pair, %d seeds of %lld s: Engle-Granger rejects at 5%% in %d/%d, Johansen rank >= 1 in %d/%d\n", seeds,
                static_cast<long long>(secs), detected, seeds, rank1, seeds);
    std::printf("  3x3x3 grid (entry, exit, Kalman delta): best SR per 10 s sample %s, PnL %.0f +- %.0f tick-lots, DSR %s, PBO %s\n",
                pm(psr).c_str(), ppnl.mean(), ppnl.se(), pm(pdsr).c_str(), pm(ppbo).c_str());
    std::printf("ML signal, %d seeds, purged CV (k=5, embargo 0.01) AUC: logistic %s, ridge %s, gbt %s\n", seeds, pm(auc[0]).c_str(),
                pm(auc[1]).c_str(), pm(auc[2]).c_str());
    std::printf("  shuffled labels AUC: logistic %s, ridge %s, gbt %s\n", pm(shuf[0]).c_str(), pm(shuf[1]).c_str(), pm(shuf[2]).c_str());
    std::printf("  12-config backtest on a fresh market (taker orders pay the spread): best SR %s, best PnL %.0f +- %.0f "
                "tick-lots (%s), DSR %s, PBO %s\n", pm(msr).c_str(), mpnl.mean(), mpnl.se(),
                mpnl.mean() < 0 ? "the signal LOSES money after the spread" : "positive", pm(mdsr).c_str(), pm(mpbo).c_str());
    std::printf("pure-noise control (50 iid series, %d seeds): DSR %s, PBO %s\n", noise_seeds, pm(ndsr).c_str(), pm(npbo).c_str());
    if (!c.mini && !c.quick) out.ok = npbo.mean() >= 0.35 && npbo.mean() <= 0.65 && ndsr.mean() < 0.95;
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
