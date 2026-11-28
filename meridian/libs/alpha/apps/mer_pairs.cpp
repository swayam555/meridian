// mer_pairs [--seed=1] [--seconds=3600] [--half_life=20] [--spread_sd=12] [--beta=1.5] [--entry=2] [--exit=0.5] [--stop=4]
//           [--delta=1e-4] [--unit=5] [--cost=3] [--out=mer_pairs_equity.csv]
// Simulates a cointegrated pair (common random walk + OU spread, quoted by an anchor market maker inside two ZI markets),
// screens it the way a research workflow would (Engle-Granger both ways, Johansen, OU fit of the spread, Bertram bands),
// then runs the Kalman pairs strategy on a fresh copy of the same market. Everything is simulated: the numbers say
// nothing about real markets.
#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

#include <qc/cli.hpp>
#include <qc/csv.hpp>

#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/alpha/pairs.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"

using namespace meridian;
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;
// false if a side of the book is empty (best price kNoPx).
bool mid_of(const exchange::Engine& e, SymbolId s, double& mid) {
    const auto b = e.book(s);
    if (b.best_bid() == kNoPx || b.best_ask() == kNoPx) return false;
    mid = 0.5 * (static_cast<double>(b.best_bid()) + static_cast<double>(b.best_ask()));
    return true;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"seed", "seconds", "half_life", "spread_sd", "beta", "entry", "exit", "stop", "delta", "unit", "cost", "out"});
        alpha::PairSimConfig sc;
        sc.seed = a.get_u64("seed", 1);
        const std::int64_t secs = a.get_int("seconds", 3600);
        sc.horizon = secs * kSec;
        sc.half_life_s = a.get_double("half_life", 20.0), sc.spread_sd_ticks = a.get_double("spread_sd", 12.0);
        sc.beta = a.get_double("beta", 1.5);

        // 1. research: sample the mids once per second on a copy of the market without the strategy
        std::vector<double> y, x;
        {
            alpha::PairMarket m(sc);
            for (std::int64_t t = 30; t <= secs; ++t) {
                m.sim_y().run_until(t * kSec), m.sim_x().run_until(t * kSec);
                double my = 0.0, mx = 0.0;
                if (mid_of(m.engine(), sc.sym_y, my) && mid_of(m.engine(), sc.sym_x, mx)) y.push_back(my), x.push_back(mx);
            }
        }
        const auto eg = alpha::engle_granger(y, x), eg2 = alpha::engle_granger(x, y);
        std::printf("EG  y~x: beta %.4f stat %.2f (5%% crit %.2f)   x~y: stat %.2f\n", eg.beta, eg.resid_adf.stat, eg.crit5, eg2.resid_adf.stat);
        numerics::Mat Y(static_cast<int>(y.size()), 2);
        for (std::size_t i = 0; i < y.size(); ++i) Y(static_cast<int>(i), 0) = y[i], Y(static_cast<int>(i), 1) = x[i];
        const auto jo = alpha::johansen(Y, 1, alpha::Trend::Const);
        std::printf("Johansen: rank(5%%) %d, trace %.2f / %.2f (95%% cv %.2f / %.2f)\n", jo.rank5, jo.trace[0], jo.trace[1], jo.trace_cv95[0], jo.trace_cv95[1]);
        const auto ou = alpha::ou_fit(eg.resid, 1.0);  // dt = 1 s
        if (ou.ok) {
            std::printf("OU spread: theta %.4f/s (se %.4f) half-life %.1f s sigma %.3f ticks/sqrt(s) (true half-life %.1f s)\n", ou.theta, ou.se_theta, ou.half_life, ou.sigma, sc.half_life_s);
            const auto bands = alpha::bertram_optimal(ou, a.get_double("cost", 3.0));
            std::printf("Bertram bands (cost %.1f ticks): +-%.2f ticks about the mean, return %.3f ticks/s\n", a.get_double("cost", 3.0), bands.entry - ou.mu, bands.expected_return_per_time);
        } else {
            std::printf("OU spread: not mean reverting (AR(1) slope outside (0, 1))\n");
        }

        // 2. the strategy
        alpha::PairMarket m(sc);
        alpha::PairsConfig pc;
        pc.entry_z = a.get_double("entry", 2.0), pc.exit_z = a.get_double("exit", 0.5), pc.stop_z = a.get_double("stop", 4.0);
        pc.kalman_delta = a.get_double("delta", 1e-4), pc.unit = a.get_int("unit", 5);
        pc.flatten_at = sc.horizon - 60 * kSec;
        alpha::PairsStrategy strat(pc);
        auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
        bt::RunConfig rc;
        rc.seed = sc.seed, rc.start = 5 * kSec, rc.end = sc.horizon;
        const auto r = bt::run_sim_multi(rc, m.sims(), m.engine(), {sc.sym_y, sc.sym_x}, strat, *lat);
        std::printf("pairs: entries %lld, round trips %lld, stops %lld, fills %zu, final position (%lld, %lld), final PnL %.1f tick-lots, beta %.3f\n",
                    static_cast<long long>(strat.entries()), static_cast<long long>(strat.round_trips()), static_cast<long long>(strat.stops()),
                    r.fills.size(), static_cast<long long>(strat.position(pc.y)), static_cast<long long>(strat.position(pc.x)), r.final_pnl, strat.beta());
        qc::CsvWriter csv(a.get_str("out", "mer_pairs_equity.csv"), {"t_ns", "equity"});
        for (const auto& [t, e] : r.equity) csv.row({static_cast<std::int64_t>(t), e});
        std::printf("hash: %016llx\n", static_cast<unsigned long long>(r.hash));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_pairs: %s\n", e.what());
        return 2;
    }
}
