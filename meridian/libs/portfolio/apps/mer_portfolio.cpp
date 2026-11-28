// mer_portfolio [--n=8 --T=250 --seed=1 --rf=0.02 --delta=2.5 --tau=0.05 --long_only=1]
// Simulates T return observations of n assets with one common factor, estimates a Ledoit-Wolf covariance and prints
// min-variance, max-Sharpe, ERC, HRP and Black-Litterman weights side by side.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include <qc/cli.hpp>
#include <qc/rng.hpp>

#include "meridian/portfolio/black_litterman.hpp"
#include "meridian/portfolio/hrp.hpp"
#include "meridian/portfolio/kelly.hpp"
#include "meridian/portfolio/markowitz.hpp"
#include "meridian/portfolio/risk_parity.hpp"
#include "meridian/risk/shrinkage.hpp"

using namespace meridian;

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"n", "T", "seed", "rf", "delta", "tau", "long_only"});
        const int n = static_cast<int>(a.get_int("n", 8)), T = static_cast<int>(a.get_int("T", 250));
        const double rf = a.get_double("rf", 0.02), delta = a.get_double("delta", 2.5), tau = a.get_double("tau", 0.05);
        qc::RngStream rng(a.get_u64("seed", 1), 0, 10);
        numerics::Mat X(T, n);
        numerics::Vec mu(static_cast<std::size_t>(n));
        for (int j = 0; j < n; ++j) mu[static_cast<std::size_t>(j)] = 0.04 + 0.08 * j / std::max(1, n - 1);
        for (int t = 0; t < T; ++t) {
            const double f = rng.normal();
            for (int j = 0; j < n; ++j)
                X(t, j) = (mu[static_cast<std::size_t>(j)] + (0.1 + 0.2 * j / std::max(1, n - 1)) * (0.6 * f + 0.8 * rng.normal())) / 1.0;
        }
        const auto lw = risk::ledoit_wolf(X);
        const numerics::Mat& S = lw.cov;
        numerics::Vec mean(static_cast<std::size_t>(n), 0.0);
        for (int j = 0; j < n; ++j) {
            for (int t = 0; t < T; ++t) mean[static_cast<std::size_t>(j)] += X(t, j) / T;
        }
        portfolio::Constraints c;
        c.long_only = a.get_int("long_only", 1) != 0;
        const auto mv = portfolio::min_variance(S, c);
        const auto ms = portfolio::max_sharpe(mean, S, rf, c);
        const auto er = portfolio::erc(S);
        const auto hr = portfolio::hrp(S);
        const numerics::Vec wm(static_cast<std::size_t>(n), 1.0 / n);
        numerics::Mat P(1, n);
        P(0, n - 1) = 1.0;
        P(0, 0) = -1.0;  // view: last asset beats the first by 5%
        numerics::Mat Om(1, 1);
        Om(0, 0) = 0.05 * tau * (S(0, 0) + S(n - 1, n - 1) - 2 * S(0, n - 1));
        const auto bl = portfolio::black_litterman(S, wm, delta, tau, P, {0.05}, Om);
        std::printf("n=%d T=%d LW delta=%.4f, long_only=%d\n", n, T, lw.delta, c.long_only ? 1 : 0);
        std::printf("%-5s %9s %9s %9s %9s %9s\n", "asset", "min-var", "max-shrp", "erc", "hrp", "bl");
        const auto at = [](const numerics::Vec& v, int i) { return v.empty() ? NAN : v[static_cast<std::size_t>(i)]; };
        for (int i = 0; i < n; ++i)
            std::printf("%-5d %9.4f %9.4f %9.4f %9.4f %9.4f\n", i, at(mv.w, i), at(ms.w, i), at(er, i), at(hr, i), at(bl.w, i));
        std::printf("min-var vol %.4f (kkt %.1e); max-Sharpe ret %.4f vol %.4f (kkt %.1e)\n", mv.vol, mv.kkt, ms.exp_ret, ms.vol, ms.kkt);
        std::printf("Kelly: binary(p=0.6,b=1) f*=%.4f g=%.7f; gaussian(0.06,0.2) f*=%.4f\n", portfolio::kelly_binary(0.6, 1.0),
                    portfolio::kelly_growth_binary(0.6, 1.0, 0.2), portfolio::kelly_gaussian(0.06, 0.2));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_portfolio: %s\n", e.what());
        return 1;
    }
}
