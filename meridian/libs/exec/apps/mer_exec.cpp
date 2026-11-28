// mer_exec --mode=frontier|ow|run
//   frontier: Almgren-Chriss efficient frontier (E, sd of cost) over a lambda grid.
//   ow:       Obizhaeva-Wang optimal blocks and rate, with the propagator-QP schedule on a grid for comparison.
//   run:      --algo=twap|vwap|pov|ac|ow --qty=N --slices=N --side=buy|sell --seed=N --offset=TICKS: one parent order on
//             a simulated ZI market (SimVenue), printing the fills and the implementation shortfall decomposition.
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <vector>

#include <qc/cli.hpp>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/exec/almgren_chriss.hpp"
#include "meridian/exec/exec_strategy.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"
#include "meridian/exec/propagator.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

using namespace meridian;
namespace ex = meridian::exec;

namespace {
constexpr Ts kSec = 1'000'000'000;

void frontier(const qc::Args& a) {
    ex::AcParams p{a.get_double("X", 1e6), a.get_double("T", 5.0), static_cast<int>(a.get_int("N", 5)), 0.95, 2.5e-6, 2.5e-7, 0.0, 0.0625};
    std::vector<double> lam;
    for (double l = 1e-8; l < 1e-3; l *= 3.0) lam.push_back(l);
    lam.insert(lam.begin(), 0.0);
    const std::vector<ex::AcCost> f = ex::ac_frontier(p, lam);
    std::printf("Almgren-Chriss frontier: X=%g T=%g N=%d sigma=%g eta=%g gamma=%g eps=%g\n%12s %14s %14s %10s\n", p.X, p.T, p.N, p.sigma,
                p.eta, p.gamma, p.epsilon, "lambda", "E[cost]", "sd[cost]", "kappa*T");
    for (std::size_t i = 0; i < f.size(); ++i) {
        ex::AcParams q = p;
        q.lambda = lam[i];
        std::printf("%12.3g %14.6g %14.6g %10.3f\n", lam[i], f[i].mean, std::sqrt(f[i].var), ex::ac_kappa_discrete(q) * p.T);
    }
}

void ow(const qc::Args& a) {
    const double X = a.get_double("X", 1.0), T = a.get_double("T", 1.0), rho = a.get_double("rho", 2.0);
    const ex::OwSolution s = ex::ow_optimal(X, T, rho);
    std::printf("Obizhaeva-Wang: X=%g T=%g rho=%g  x0=xT=%.6f  rate=%.6f  cost=%.6f\n", X, T, rho, s.x0, s.rate, ex::ow_optimal_cost(X, T, rho));
    const int N = static_cast<int>(a.get_int("N", 400));
    std::vector<double> t(static_cast<std::size_t>(N) + 1);
    for (int k = 0; k <= N; ++k) t[static_cast<std::size_t>(k)] = T * k / N;
    const ex::PropagatorOpt o = ex::propagator_optimal(X, t, *ex::exp_kernel(rho), false);
    std::printf("propagator QP (exp kernel, N=%d): x_0=%.6f x_N=%.6f interior rate=%.6f cost=%.6f min_eig=%.3g\n", N, o.x.front(), o.x.back(),
                o.x[static_cast<std::size_t>(N / 2)] / (T / N), o.cost, o.min_eig);
}

void run(const qc::Args& a) {
    ex::ExecConfig c;
    const std::string algo = a.get_str("algo", "twap");
    c.algo = algo == "vwap" ? ex::ExecConfig::Algo::Vwap : algo == "pov" ? ex::ExecConfig::Algo::Pov
           : algo == "ac" ? ex::ExecConfig::Algo::Ac : algo == "ow" ? ex::ExecConfig::Algo::Ow : ex::ExecConfig::Algo::Twap;
    if (algo != "twap" && algo != "vwap" && algo != "pov" && algo != "ac" && algo != "ow") throw std::invalid_argument("unknown --algo");
    c.side = a.get_str("side", "buy") == "sell" ? Side::Sell : Side::Buy;
    c.qty = a.get_int("qty", 40), c.slices = static_cast<int>(a.get_int("slices", 10)), c.limit_offset_ticks = static_cast<int>(a.get_int("offset", 0));
    c.ac_lambda = a.get_double("lambda", 50.0), c.pov.rate = a.get_double("rate", 0.25), c.pov.min_child = 1;
    c.start = 20 * kSec, c.end = 60 * kSec;
    const std::uint64_t seed = a.get_u64("seed", 1);
    exchange::Engine eng({1u << 15});
    flow::SimConfig sc;
    sc.seed = seed, sc.horizon = 100 * kSec, sc.sym = flow::sim_symbol();
    flow::MarketSim sim(sc, eng);
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    backtest::RunConfig cfg;
    cfg.seed = seed, cfg.start = 10 * kSec, cfg.end = 90 * kSec;
    ex::ExecStrategy strat(c, 1);
    const auto lat = backtest::constant_latency(100'000, 50'000, 50'000);
    const backtest::BacktestResult r = backtest::run_sim(cfg, sim, eng, 1, strat, *lat);
    std::printf("%s %s qty=%lld slices=%d: filled %lld in %zu fills, orders %lld, rejects %lld, hash %016llx\n", strat.name().c_str(),
                a.get_str("side", "buy").c_str(), static_cast<long long>(c.qty), c.slices, static_cast<long long>(strat.filled()),
                strat.fills().size(), static_cast<long long>(r.orders_sent), static_cast<long long>(r.rejects), static_cast<unsigned long long>(r.hash));
    const ex::IsBreakdown b = strat.shortfall();
    std::printf("IS (tick-lots): decision %lld arrival %lld end %lld | delay %.1f impact/timing %.1f opportunity %.1f fees %.4f | total %.4f\n",
                static_cast<long long>(strat.decision_px()), static_cast<long long>(strat.arrival_px()), static_cast<long long>(strat.end_px()),
                b.delay, b.impact_timing, b.opportunity, b.fees, b.total);
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"mode", "X", "T", "N", "rho", "algo", "qty", "slices", "side", "seed", "offset", "lambda", "rate"});
        const std::string mode = a.get_str("mode", "frontier");
        if (mode == "frontier") frontier(a);
        else if (mode == "ow") ow(a);
        else if (mode == "run") run(a);
        else {
            std::fprintf(stderr, "usage: mer_exec --mode=frontier|ow|run [...]\n");
            return 2;
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_exec: %s\n", e.what());
        return 1;
    }
}
