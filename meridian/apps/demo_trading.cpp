// Acts 6 and 7: market making (DEMO H7) in SimVenue and ReplayVenue, and execution plus the pre-registered metaorder
// impact experiment (DEMO H6). Nothing here is tuned: parameters are the ones fixed by WP-16 and WP-17.
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include <qc/csv.hpp>
#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "demo_acts.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/replay_venue.hpp"
#include "meridian/core/config.hpp"
#include "meridian/exec/almgren_chriss.hpp"
#include "meridian/exec/impact_experiment.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/mm/grid_stats.hpp"
#include "meridian/mm/mm_experiment.hpp"

namespace meridian::demo {
namespace bt = meridian::backtest;
using Model = mm::MmConfig::Model;

namespace {
constexpr Ts kSec = 1'000'000'000;
const char* model_name(Model m) { return m == Model::Symmetric ? "symmetric" : m == Model::AvellanedaStoikov ? "as" : "glft"; }

// Records the strategy-free market of one seed (the mm experiment's latent crowd) as an ITCH file.
void record_market(const std::string& path, std::uint64_t seed, Ts horizon) {
    struct Tap final : flow::CommandBoundarySink {
        feed::ItchFileWriter w;
        feed::ItchPublisher pub;
        Tap(const std::string& p, const exchange::SymbolSpec& s)
            : w(p), pub({s}, [this](std::span<const std::byte> m) { w.write(m); }) {}
        void on_event(const exchange::Event& e) override { pub.on_event(e); }
        void on_command_end(Ts) override { pub.end_of_command(); }
    };
    exchange::Engine eng({1u << 16});
    flow::SimConfig sc;
    sc.seed = seed, sc.horizon = horizon, sc.sym = flow::sim_symbol(1);
    flow::MarketSim sim(sc, eng);
    sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    Tap tap(path, sc.sym);
    sim.add_sink(&tap);
    sim.run_until(horizon);
    tap.w.flush();
}

struct Replayed {
    double pnl = 0.0, sd_q = 0.0;
    std::int64_t fills = 0;
    std::uint64_t hash = 0;
};

Replayed replay_mm(const mm::MmConfig& cfg, const std::string& itch, std::uint64_t seed, Ts burn, Ts run) {
    mm::MmStrategy strat(cfg, 1);
    bt::RunConfig rc;
    rc.seed = seed, rc.start = burn, rc.end = burn + run, rc.equity_sample_ns = 60 * kSec;
    const auto lat = bt::lognormal_latency(200'000, 0.3, 300'000, 0.3, 100'000);  // as in mm_experiment
    const auto r = bt::run_replay(rc, itch, 2, strat, *lat, {bt::QueueModelKind::L3Fifo, 2.0});
    return {r.final_pnl, strat.stats().sd_q, static_cast<std::int64_t>(r.fills.size()), r.hash};
}
}  // namespace

ActResult act_mm(const Ctx& c) {
    banner("act 6: market making");
    ActResult out;
    core::StateHasher h;
    const int seeds = static_cast<int>(c.size(20, 4, 2));
    const Ts burn = c.size(1800, 300, 20) * kSec, run = c.size(3600, 600, 120) * kSec;
    double A = 0.177, k = 0.605;
    if (!c.mini) {
        mm::CalibrationSpec cs;
        cs.burn_ns = burn, cs.run_ns = run;
        const auto cal = mm::calibrate_intensity(cs, c.threads);
        A = cal.fit.A, k = cal.fit.k;
    }
    std::printf("fill intensity from a depth probe on calibration seeds 101-104: A = %.4g /s, k = %.4g /tick\n", A, k);
    const std::vector<Model> models{Model::Symmetric, Model::AvellanedaStoikov, Model::Glft};
    const std::vector<double> gammas = c.mini ? std::vector<double>{0.1} : std::vector<double>{0.03, 0.1, 0.3};
    const std::vector<double> kscales = c.mini ? std::vector<double>{1.0} : std::vector<double>{0.5, 1.0, 2.0};
    struct Cfg {
        mm::MmConfig mc;
        double gamma, kscale;
    };
    std::vector<Cfg> cfgs;
    for (Model m : models)
        for (double g : gammas)
            for (double ks : kscales) {
                mm::MmConfig mc;
                mc.model = m, mc.gamma = g, mc.k = k * ks, mc.A = A, mc.max_inv = 10;
                cfgs.push_back({mc, g, ks});
            }
    std::vector<mm::RunSpec> specs;
    for (const auto& f : cfgs)
        for (int s = 0; s < seeds; ++s) {
            mm::RunSpec rs;
            rs.cfg = f.mc, rs.seed = 1 + static_cast<std::uint64_t>(s), rs.burn_ns = burn, rs.run_ns = run;
            if (c.mini) rs.zi_market = true, rs.equity_sample_ns = 10 * kSec;
            specs.push_back(rs);
        }
    std::printf("%zu configurations x %d seeds, %lld s each after %lld s burn-in\n", cfgs.size(), seeds,
                static_cast<long long>(run / kSec), static_cast<long long>(burn / kSec));
    const auto res = mm::run_mm_batch(specs, c.threads);
    const auto R = static_cast<std::size_t>(seeds);

    qc::CsvWriter csv(out_path(c, "h7_mm.csv"),
                      {"venue", "model", "gamma", "kscale", "seed", "pnl_ticks", "sd_q", "fills", "markout_1s", "markout_10s"});
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& f = cfgs[i / R];
        csv.row({std::string("sim"), std::string(model_name(f.mc.model)), f.gamma, f.kscale, static_cast<std::int64_t>(specs[i].seed),
                 res[i].pnl, res[i].st.sd_q, res[i].fills, res[i].st.markout_1s, res[i].st.markout_10s});
        h.u64(res[i].hash);
    }

    // Headline cell gamma = 0.1, kscale = 1: paired by seed against the symmetric quoter.
    std::vector<std::size_t> head;
    for (std::size_t i = 0; i < cfgs.size(); ++i)
        if (cfgs[i].gamma == 0.1 && cfgs[i].kscale == 1.0) head.push_back(i);
    std::printf("headline cell gamma 0.1, kscale 1 (PnL in ticks per run, mean +- se over %d seeds):\n", seeds);
    for (std::size_t i : head) {
        qc::RunningStats pnl, sd, dp, ratio, mo1, mo10, fills;
        for (std::size_t s = 0; s < R; ++s) {
            const auto& r = res[i * R + s];
            const auto& sym = res[head[0] * R + s];
            pnl.add(r.pnl), sd.add(r.st.sd_q), dp.add(r.pnl - sym.pnl), mo1.add(r.st.markout_1s), mo10.add(r.st.markout_10s);
            fills.add(static_cast<double>(r.fills));
            if (sym.st.sd_q > 0) ratio.add(r.st.sd_q / sym.st.sd_q);
        }
        std::printf("  %-9s PnL %7.1f +- %5.1f  sd(q) %5.2f +- %4.2f  (%.0f%% below symmetric)  dPnL %+7.1f +- %5.1f  fills %.0f  "
                    "markout 1s %.2f 10s %.2f\n", model_name(cfgs[i].mc.model), pnl.mean(), pnl.se(), sd.mean(), sd.se(),
                    100.0 * (1.0 - ratio.mean()), dp.mean(), dp.se(), fills.mean(), mo1.mean(), mo10.mean());
        if (cfgs[i].mc.model == Model::AvellanedaStoikov && !c.mini) {
            qc::RunningStats base;
            for (std::size_t s = 0; s < R; ++s) base.add(res[head[0] * R + s].st.sd_q);
            out.ok &= sd.mean() < base.mean();  // the one hard property: AS controls inventory
        }
    }

    if (cfgs.size() >= 2) {
        // Overfitting statistics per seed (60 one-minute increments per config), then averaged over seeds.
        std::vector<std::vector<double>> pooled(cfgs.size());
        qc::RunningStats dsr_s, pbo_s;
        const int blocks = 8;
        for (std::size_t s = 0; s < R; ++s) {
            std::vector<std::vector<double>> cols(cfgs.size());
            qc::RunningStats sr_var;
            mm::SharpeStats best{-1e300, 0, 3, 2};
            for (std::size_t i = 0; i < cfgs.size(); ++i) {
                const auto& eq = res[i * R + s].equity;
                for (std::size_t t = 1; t < eq.size(); ++t) cols[i].push_back(eq[t] - eq[t - 1]);
                pooled[i].insert(pooled[i].end(), cols[i].begin(), cols[i].end());
                const auto st = mm::sharpe_stats(cols[i]);
                sr_var.add(st.sr);
                if (st.sr > best.sr) best = st;
            }
            if (cols[0].size() < 2 * blocks) continue;
            dsr_s.add(mm::dsr(best.sr, best.n, best.skew, best.kurt, static_cast<std::int64_t>(cfgs.size()), sr_var.variance()));
            pbo_s.add(mm::pbo_cscv(cols, blocks).pbo);
        }
        std::size_t best = 0;
        std::vector<mm::SharpeStats> sh;
        qc::RunningStats srs;
        for (std::size_t i = 0; i < cfgs.size(); ++i) {
            sh.push_back(mm::sharpe_stats(pooled[i]));
            srs.add(sh[i].sr);
            if (sh[i].sr > sh[best].sr) best = i;
        }
        const double d = mm::dsr(sh[best].sr, sh[best].n, sh[best].skew, sh[best].kurt, static_cast<std::int64_t>(cfgs.size()), srs.variance());
        std::printf("grid of %zu: best pooled %s gamma %.3g kscale %.3g, per-minute SR %.3f\n", cfgs.size(),
                    model_name(cfgs[best].mc.model), cfgs[best].gamma, cfgs[best].kscale, sh[best].sr);
        std::printf("  per-seed average over %lld seeds: DSR %.3f +- %.3f, PBO %.3f +- %.3f   (pooled single number DSR %.3f; "
                    "iid assumed, strongly correlated configs: not evidence of profitability)\n",
                    static_cast<long long>(dsr_s.n()), dsr_s.mean(), dsr_s.se(), pbo_s.mean(), pbo_s.se(), d);
        qc::CsvWriter g(out_path(c, "h7_mm_grid.csv"), {"configs", "seeds", "dsr_mean", "dsr_se", "pbo_mean", "pbo_se", "dsr_pooled"});
        g.row({static_cast<std::int64_t>(cfgs.size()), static_cast<std::int64_t>(seeds), dsr_s.mean(), dsr_s.se(), pbo_s.mean(), pbo_s.se(), d});
        h.f64(dsr_s.mean()), h.f64(pbo_s.mean()), h.f64(d);
    }

    // The same strategies replayed against a recording of the strategy-free market (no impact, L3 FIFO queue).
    std::vector<Replayed> rep(head.size() * R);
    const std::string scratch = out_path(c, "mm_itch_" + std::to_string(::getpid()));
    std::filesystem::create_directories(scratch);
    qc::parallel_blocks(seeds, std::min(c.threads, 4u), [&](std::int64_t s) {
        const std::string itch = scratch + "/seed" + std::to_string(s) + ".itch";
        record_market(itch, 1 + static_cast<std::uint64_t>(s), burn + run);
        for (std::size_t m = 0; m < head.size(); ++m)
            rep[m * R + static_cast<std::size_t>(s)] =
                replay_mm(cfgs[head[m]].mc, itch, 1 + static_cast<std::uint64_t>(s), burn, run);
        std::filesystem::remove(itch);
    });
    std::filesystem::remove_all(scratch);
    std::printf("ReplayVenue on the recorded ITCH (strategy-free market, no impact), same cell:\n");
    for (std::size_t m = 0; m < head.size(); ++m) {
        qc::RunningStats pnl, sd, gap, fills;
        for (std::size_t s = 0; s < R; ++s) {
            const auto& r = rep[m * R + s];
            pnl.add(r.pnl), sd.add(r.sd_q), fills.add(static_cast<double>(r.fills)), gap.add(r.pnl - res[head[m] * R + s].pnl);
            csv.row({std::string("replay"), std::string(model_name(cfgs[head[m]].mc.model)), 0.1, 1.0, static_cast<std::int64_t>(1 + s),
                     r.pnl, r.sd_q, r.fills, 0.0, 0.0});
            h.u64(r.hash);
        }
        std::printf("  %-9s PnL %7.1f +- %5.1f  sd(q) %5.2f  fills %.0f   replay - sim PnL %+7.1f +- %5.1f\n",
                    model_name(cfgs[head[m]].mc.model), pnl.mean(), pnl.se(), sd.mean(), fills.mean(), gap.mean(), gap.se());
    }
    out.digest = h.digest();
    return out;
}

ActResult act_exec(const Ctx& c) {
    banner("act 7: execution");
    ActResult out;
    core::StateHasher h;
    exec::AcParams p{10000, 600, 20, 0.05, 0.02, 0.0005, 0.0, 0.0};
    std::printf("Almgren-Chriss frontier (X=10000 lots, T=600 s, N=20, sigma 0.05, eta 0.02):\n");
    for (double kt : {0.0, 0.5, 1.0, 2.0, 4.0}) {
        p.lambda = kt > 0 ? exec::ac_lambda_for_kappaT(p, kt) : 0.0;
        const auto s = exec::ac_discrete(p);
        const auto cost = exec::ac_cost(p, s);
        std::printf("  kappa T %.1f: lambda %.3g  E[cost] %.0f  sd %.0f  first child %.0f lots\n", kt, p.lambda, cost.mean,
                    std::sqrt(cost.var), s.trades.front());
        h.f64(cost.mean), h.f64(cost.var);
    }
    const auto ow = exec::ow_optimal(10000, 600, 0.01);
    std::printf("Obizhaeva-Wang (rho 0.01 /s): blocks %.1f and %.1f lots, rate %.3f lots/s, cost %.0f\n", ow.x0, ow.xT, ow.rate,
                exec::ow_optimal_cost(10000, 600, 0.01));
    h.f64(ow.x0), h.f64(ow.rate);

    core::Config cfg;  // empty = the pre-registered design
    if (c.mini) {
        for (const auto& [key, v] : {std::pair{"seeds", "3"}, {"burn_s", "300"}, {"duration_s", "30"}, {"slices", "10"}, {"boot_reps", "50"}})
            cfg.set(key, v);
    } else if (c.quick) {
        cfg.set("seeds", "12"), cfg.set("burn_s", "600"), cfg.set("boot_reps", "200");
    } else if (c.reduced) {
        cfg.set("seeds", "120");
    }
    if (c.mini || c.quick || c.reduced) std::printf("NOTE: reduced sizes, NOT the pre-registered impact design\n");
    std::fputs(exec::impact_pre_registration(), stdout);
    std::fflush(stdout);
    const auto r = exec::run_impact_experiment(cfg, c.threads);
    for (const auto& pt : r.curve)
        std::printf("  Q/V %.4f: paired impact/sigma %+.4f +- %.4f (n=%lld)\n", pt.q_over_v, pt.impact_over_sigma, pt.se,
                    static_cast<long long>(pt.n));
    std::printf("delta = %.3f, 95%% CI [%.3f, %.3f], R2 %.3f, buckets %d; secondary NLS delta %.3f [%.3f, %.3f]; decay ratio %.3f\n",
                r.exponent, r.ci_lo, r.ci_hi, r.r2, r.buckets_used, r.exponent_nls, r.nls_ci_lo, r.nls_ci_hi, r.decay_ratio_after);
    std::printf("OUTCOME: %s\n", r.outcome.c_str());
    exec::write_impact_csv(out_path(c, "h6_impact.csv"), r);
    h.f64(r.exponent), h.f64(r.ci_lo), h.f64(r.ci_hi);
    for (const auto& row : r.rows) h.f64(row.mid_start), h.f64(row.mid_end), h.i64(row.filled);
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
