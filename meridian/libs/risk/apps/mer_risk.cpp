// mer_risk <var|garch|lw|backtest> [--key=value ...]
//   var      --c=0.99 --mu=0 --sigma=1 --nu=4 --n=200000 --seed=1 --threads=4
//   garch    --omega=1e-6 --alpha=0.08 --beta=0.90 --n=20000 --seed=1
//   lw       --T=60 --p=20 --seed=1
//   backtest --n=250 --x=3 --p=0.01 --seed=1
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include <qc/cli.hpp>
#include <qc/rng.hpp>

#include "meridian/numerics/eigen.hpp"
#include "meridian/numerics/special.hpp"
#include "meridian/risk/backtest.hpp"
#include "meridian/risk/evt.hpp"
#include "meridian/risk/garch.hpp"
#include "meridian/risk/rmt.hpp"
#include "meridian/risk/shrinkage.hpp"
#include "meridian/risk/var.hpp"

using namespace meridian::risk;

namespace {
void row(const char* name, VarEs v) { std::printf("%-22s VaR = %.6f   ES = %.6f\n", name, v.var, v.es); }

int cmd_var(const qc::Args& a) {
    const double c = a.get_double("c", 0.99), mu = a.get_double("mu", 0.0), sigma = a.get_double("sigma", 1.0);
    const double nu = a.get_double("nu", 4.0);
    const int n = static_cast<int>(a.get_int("n", 200000));
    const auto seed = a.get_u64("seed", 1);
    std::printf("confidence %.4f, losses reported positive\n", c);
    row("normal", normal_param(mu, sigma, c));
    row("student-t (scale)", student_t_param(mu, sigma, nu, c));
    row("cornish-fisher (0,0)", cornish_fisher(mu, sigma, 0.0, 0.0, c));
    qc::RngStream rng(seed, 0, 10);
    std::vector<double> pnl(static_cast<std::size_t>(n));
    for (double& x : pnl) x = mu + sigma * rng.normal();
    row("historical (sim N)", historical(pnl, c));
    meridian::numerics::Mat cov(2, 2);
    cov(0, 0) = cov(1, 1) = sigma * sigma;
    row("monte-carlo (2 assets)", monte_carlo({0.5, 0.5}, {mu, mu}, cov, c, n, seed, static_cast<unsigned>(a.get_int("threads", 4))));
    return 0;
}

int cmd_garch(const qc::Args& a) {
    const Garch11 t{a.get_double("omega", 1e-6), a.get_double("alpha", 0.08), a.get_double("beta", 0.90), 0.0, 0, true};
    const auto r = garch_simulate(t, a.get_int("n", 20000), a.get_u64("seed", 1));
    const Garch11 f = garch_fit(r);
    std::printf("true   omega=%.4g alpha=%.4f beta=%.4f\n", t.omega, t.alpha, t.beta);
    std::printf("fitted omega=%.4g alpha=%.4f beta=%.4f loglik=%.3f iters=%d converged=%d\n", f.omega, f.alpha, f.beta, f.loglik,
                f.iters, f.converged ? 1 : 0);
    return 0;
}

int cmd_lw(const qc::Args& a) {
    const int T = static_cast<int>(a.get_int("T", 60)), p = static_cast<int>(a.get_int("p", 20));
    qc::RngStream rng(a.get_u64("seed", 1), 0, 10);
    meridian::numerics::Mat X(T, p);
    for (int t = 0; t < T; ++t) {  // one common factor, unequal idiosyncratic volatilities (truth is not a multiple of I)
        const double f = rng.normal();
        for (int j = 0; j < p; ++j) X(t, j) = 0.5 * f + (0.5 + 1.5 * j / std::max(1, p - 1)) * rng.normal();
    }
    const auto S = sample_cov(X, false);
    const auto lw = ledoit_wolf(X);
    const auto es = meridian::numerics::sym_eigen(S).values, el = meridian::numerics::sym_eigen(lw.cov).values;
    std::printf("T=%d p=%d delta=%.6f\n", T, p, lw.delta);
    std::printf("eig(sample)  min=%.4f max=%.4f cond=%.2f\n", es.front(), es.back(), es.back() / es.front());
    std::printf("eig(LW)      min=%.4f max=%.4f cond=%.2f\n", el.front(), el.back(), el.back() / el.front());
    const auto mp = marchenko_pastur(static_cast<double>(p) / T);
    std::printf("MP edges for q=%.3f: [%.4f, %.4f]\n", static_cast<double>(p) / T, mp.lo, mp.hi);
    return 0;
}

int cmd_backtest(const qc::Args& a) {
    const std::int64_t n = a.get_int("n", 250), x = a.get_int("x", 3);
    const double p = a.get_double("p", 0.01);
    const double lr = kupiec_lr(n, x, p), crit = meridian::numerics::chi2_inv(0.95, 1.0);
    std::printf("Kupiec n=%lld x=%lld p=%.4f: LR=%.4f (5%% critical %.4f) -> %s\n", static_cast<long long>(n),
                static_cast<long long>(x), p, lr, crit, lr < crit ? "accept" : "reject");
    const char* zone[] = {"green", "yellow", "red"};
    std::printf("Basel zone: %s\n", zone[static_cast<int>(basel_zone(x))]);
    qc::RngStream rng(a.get_u64("seed", 1), 0, 10);
    std::vector<int> hits(static_cast<std::size_t>(n));
    for (int& h : hits) h = rng.uniform() < p ? 1 : 0;
    std::printf("simulated iid hits: LR_ind=%.4f LR_cc=%.4f (chi2(2) 5%% critical %.4f)\n", christoffersen_ind_lr(hits),
                christoffersen_cc_lr(hits, p), meridian::numerics::chi2_inv(0.95, 2.0));
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const std::string sub = argc > 1 ? argv[1] : "";
        if (sub != "var" && sub != "garch" && sub != "lw" && sub != "backtest") {
            std::fprintf(stderr, "usage: mer_risk <var|garch|lw|backtest> [--key=value ...]\n");
            return 2;
        }
        const qc::Args a(argc - 1, argv + 1,
                         {"c", "mu", "sigma", "nu", "n", "seed", "threads", "omega", "alpha", "beta", "T", "p", "x"});
        if (sub == "var") return cmd_var(a);
        if (sub == "garch") return cmd_garch(a);
        if (sub == "lw") return cmd_lw(a);
        return cmd_backtest(a);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_risk: %s\n", e.what());
        return 1;
    }
}
