// Almgren-Chriss: the ofl tests ported, plus the continuous / discrete oracles of WP-17.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include <qc/stats.hpp>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exec/almgren_chriss.hpp"

using namespace meridian;
using namespace meridian::exec;
using qc::test::close;

namespace {
AcParams base(double lambda, int N = 5) { return AcParams{1e6, 5.0, N, 0.95, 2.5e-6, 2.5e-7, lambda, 0.0625}; }
const double kLambdas[4] = {0.0, 1e-6, 2e-6, 1e-5};
std::size_t sz(int k) { return static_cast<std::size_t>(k); }
Schedule from_holdings(std::vector<double> x) {
    Schedule s;
    s.holdings = std::move(x);
    for (std::size_t k = 1; k < s.holdings.size(); ++k) s.trades.push_back(s.holdings[k - 1] - s.holdings[k]);
    return s;
}
// A unit problem with kappa T = 3 (kappa = 0.6): abs 1e-12 oracles are on X = 1.
AcParams unit(int N, double lambda = 2.0) { return AcParams{1.0, 5.0, N, 0.3, 0.5, 0.1, lambda, 0.0}; }
}  // namespace

TEST_CASE("ac continuous [H]: x(t) = X sinh(kappa (T-t)) / sinh(kappa T) at 11 points; lambda = 0 is TWAP") {
    const AcParams p = unit(10);
    const Schedule s = ac_continuous(p);
    const long double kappa = std::sqrt(static_cast<long double>(p.lambda) * p.sigma * p.sigma / p.eta);
    for (int k = 0; k <= 10; ++k) {
        const long double t = p.T * k / 10.0L;
        const long double want = p.X * sinhl(kappa * (p.T - t)) / sinhl(kappa * p.T);
        CHECK(close(s.holdings[sz(k)], static_cast<double>(want), 1e-12));  // abs 1e-12: double rounding of the formula
    }
    const Schedule tw = ac_continuous(unit(10, 0.0));
    for (int k = 0; k <= 10; ++k) CHECK(close(tw.holdings[sz(k)], 1.0 - k / 10.0, 1e-12));
    for (double n : tw.trades) CHECK(close(n, 0.1, 1e-12));
}

TEST_CASE("ac discrete [H]: Euler-Lagrange equations and O(1/N) approach to the continuous solution") {
    for (int N : {10, 100}) {
        const AcParams p = unit(N);
        const Schedule s = ac_discrete(p);
        const double tau = p.T / N, kt2 = p.lambda * p.sigma * p.sigma / (p.eta - 0.5 * p.gamma * tau);
        for (int j = 1; j < N; ++j) {
            const double lhs = s.holdings[sz(j - 1)] - 2.0 * s.holdings[sz(j)] + s.holdings[sz(j + 1)];
            CHECK(close(lhs, kt2 * tau * tau * s.holdings[sz(j)], 1e-10));  // abs 1e-10 (X = 1): roundoff of second differences
        }
        CHECK(s.holdings.front() == 1.0);
        CHECK(s.holdings.back() == 0.0);
    }
    double err[3];
    int i = 0;
    for (int N : {100, 200, 400}) {
        const AcParams p = unit(N);
        const Schedule d = ac_discrete(p), c = ac_continuous(p);
        double worst = 0.0;
        for (std::size_t k = 0; k < d.holdings.size(); ++k) worst = std::max(worst, std::fabs(d.holdings[k] - c.holdings[k]));
        err[i++] = worst;
    }
    MESSAGE("discrete vs continuous max error N=100,200,400: " << err[0] << " " << err[1] << " " << err[2]);
    CHECK(err[0] / err[1] >= 1.8);
    CHECK(err[0] / err[1] <= 2.2);
    CHECK(err[1] / err[2] >= 1.8);
    CHECK(err[1] / err[2] <= 2.2);
}

TEST_CASE("ac small kappa*T: the series and the exp branch agree at the switch point") {
    const double T = 5.0, kappa = kAcSeriesSwitch / T;
    for (double frac : {0.0, 0.1, 0.5, 0.9, 1.0}) {
        const double t_rem = frac * T;
        const double a = ac_sinh_ratio_series(kappa, t_rem, T), b = ac_sinh_ratio_direct(kappa, t_rem, T);
        CHECK(close(a, b, 0.0, 1e-10));  // rel 1e-10: the series truncation is ~1e-21 at kappa T = 0.05
    }
    // well below the switch the series is the answer; it tends to the linear (TWAP) ratio
    CHECK(close(ac_sinh_ratio(1e-12, 2.0, 5.0), 0.4, 1e-12));
    // near-zero risk aversion still gives a clean monotone schedule
    AcParams p = unit(20, 1e-14);
    const Schedule s = ac_discrete(p);
    for (std::size_t k = 1; k < s.holdings.size(); ++k) CHECK(s.holdings[k] < s.holdings[k - 1]);
}

TEST_CASE("ac cost [H]: TWAP E and V equal their closed forms") {
    for (int N : {5, 50}) {
        const AcParams p = base(0.0, N);
        const Schedule s = ac_discrete(p);
        const double tau = p.T / N, et = p.eta - 0.5 * p.gamma * tau, X = p.X;
        const double E = 0.5 * p.gamma * X * X + p.epsilon * X + et * X * X / p.T;  // (et/tau) * N * (X/N)^2
        const double V = p.sigma * p.sigma * tau * X * X * (N - 1.0) * N * (2.0 * N - 1.0) / (6.0 * N * N);
        const AcCost c = ac_cost(p, s);
        CHECK(close(c.mean, E, 0.0, 1e-12));
        CHECK(close(c.var, V, 0.0, 1e-12));
    }
}

TEST_CASE("ac cost [H]: unit-scale TWAP E and V to abs 1e-10") {
    const AcParams p = unit(20, 0.0);  // X = 1, so abs 1e-10 is the WP-17 tolerance as written
    const Schedule s = ac_discrete(p);
    const double tau = p.T / p.N, et = p.eta - 0.5 * p.gamma * tau;
    const AcCost c = ac_cost(p, s);
    CHECK(close(c.mean, 0.5 * p.gamma + et / p.T, 1e-10));
    CHECK(close(c.var, p.sigma * p.sigma * tau * 19.0 * 20.0 * 39.0 / (6.0 * 400.0), 1e-10));
}

TEST_CASE("ac 2: closed form vs tridiagonal reference") {
    for (int N : {1, 2, 10, 250})
        for (double lam : kLambdas) {
            const Schedule a = ac_discrete(base(lam, N)), b = ac_discrete_tridiagonal(base(lam, N));
            double worst = 0;
            for (std::size_t k = 0; k < a.holdings.size(); ++k) worst = std::max(worst, std::fabs(a.holdings[k] - b.holdings[k]));
            CHECK_MESSAGE(worst <= 1e-10 * 1e6, "N=" << N << " lambda=" << lam << " worst=" << worst);
        }
}

TEST_CASE("ac 3: trades sum to X, holdings monotone") {
    for (double lam : kLambdas) {
        const Schedule s = ac_discrete(base(lam));
        double sum = 0;
        for (double n : s.trades) sum += n;
        CHECK(std::fabs(sum - 1e6) < 1e-9 * 1e6);
        if (lam > 0)
            for (std::size_t k = 1; k < s.holdings.size(); ++k) CHECK(s.holdings[k] < s.holdings[k - 1]);
    }
}

TEST_CASE("ac 4: E and Var equal direct evaluation and Monte Carlo (stat)") {
    for (double lam : kLambdas) {
        const AcParams p = base(lam);
        const Schedule s = ac_discrete(p);
        const AcCost c = ac_cost(p, s);
        const double tau = p.T / p.N;
        double e = 0.0;  // trade k executes at S_{k-1} - h(n_k / tau); S_k = S_{k-1} - gamma n_k + sigma sqrt(tau) xi
        for (int k = 1; k <= p.N; ++k) {
            const double nk = s.trades[sz(k - 1)];
            e += nk * (p.gamma * (p.X - s.holdings[sz(k - 1)]) + p.epsilon + p.eta * nk / tau);
        }
        double v = 0.0;
        for (int j = 1; j <= p.N; ++j) v += p.sigma * p.sigma * tau * s.holdings[sz(j)] * s.holdings[sz(j)];
        CHECK(close(c.mean, e, 0.0, 1e-10));
        CHECK(close(c.var, v, 0.0, 1e-10));
        const std::int64_t n_paths = 200000;
        qc::RngStream rng = core::make_stream(2001, static_cast<std::uint64_t>(lam * 1e7), core::RngPurpose::TestData);
        qc::RunningStats cost;
        const double S0 = 50.0;
        for (std::int64_t i = 0; i < n_paths; ++i) {
            double S = S0, proceeds = 0.0;
            for (int k = 1; k <= p.N; ++k) {
                const double nk = s.trades[sz(k - 1)];
                proceeds += nk * (S - p.epsilon - p.eta * nk / tau);
                S += -p.gamma * nk + p.sigma * std::sqrt(tau) * rng.normal();
            }
            cost.add(p.X * S0 - proceeds);
        }
        const double se_var = c.var * std::sqrt(2.0 / static_cast<double>(n_paths - 1));
        CHECK(std::fabs(cost.mean() - c.mean) < 4.0 * cost.se());
        CHECK(std::fabs(cost.variance() - c.var) < 4.0 * se_var);
    }
}

TEST_CASE("ac 5: efficient frontier ordering") {
    const std::vector<double> lam(std::begin(kLambdas), std::end(kLambdas));
    const std::vector<AcCost> f = ac_frontier(base(0.0), lam);
    REQUIRE(f.size() == 4);
    for (std::size_t i = 1; i < f.size(); ++i) {
        CHECK(f[i].var < f[i - 1].var);
        CHECK(f[i].mean > f[i - 1].mean);
    }
}

TEST_CASE("ac 6: optimality under perturbation") {
    const AcParams p = base(2e-6);
    const Schedule s = ac_discrete(p);
    auto obj = [&](const std::vector<double>& x) {
        const AcCost c = ac_cost(p, from_holdings(x));
        return c.mean + p.lambda * c.var;
    };
    const double f0 = obj(s.holdings);
    for (int j = 1; j < p.N; ++j)
        for (double sgn : {-1.0, 1.0}) {
            std::vector<double> x = s.holdings;
            x[sz(j)] += sgn * 1e-3 * p.X;
            CHECK(obj(x) > f0);
        }
}

TEST_CASE("ac 7-8: large kappa*T and lambda inversion") {
    const AcParams b = base(0.0);
    for (double kT : {50.0, 700.0}) {
        AcParams p = b;
        p.lambda = ac_lambda_for_kappaT(b, kT);
        const Schedule s = ac_discrete(p);
        for (std::size_t k = 0; k < s.holdings.size(); ++k) {
            CHECK(std::isfinite(s.holdings[k]));
            CHECK(s.holdings[k] >= 0.0);
            CHECK(s.holdings[k] <= p.X);
            if (k > 0) CHECK(s.holdings[k] < s.holdings[k - 1]);
        }
        CHECK(close(ac_kappa_discrete(p) * p.T, kT, 0.0, 1e-12));
        if (kT == 50.0) {
            const long double kappa = 10.0L, T = 5.0L, tau = 1.0L;
            const long double ref = sinhl(kappa * (T - tau)) / sinhl(kappa * T);
            CHECK(std::fabs(static_cast<double>(s.holdings[1] / p.X) / static_cast<double>(ref) - 1.0) < 1e-12);
        }
    }
    for (double kT : {0.5, 1.0, 3.0, 50.0, 700.0}) {
        AcParams p = b;
        p.lambda = ac_lambda_for_kappaT(b, kT);
        CHECK(close(ac_kappa_discrete(p) * p.T, kT, 0.0, 1e-12));
    }
}

TEST_CASE("ac 9: eta_tilde <= 0 throws") {
    AcParams p = base(1e-6);
    p.eta = 0.5 * p.gamma * (p.T / p.N);  // eta_tilde == 0
    CHECK_THROWS_AS((void)ac_discrete(p), std::invalid_argument);
    p.eta *= 0.5;
    CHECK_THROWS_AS((void)ac_discrete(p), std::invalid_argument);
}

TEST_CASE("ac 10: round_schedule") {
    std::vector<double> n(10, 6.4);
    const auto r = round_schedule(n, 64);
    const std::vector<Qty> expect = {6, 7, 6, 7, 6, 6, 7, 6, 7, 6};
    CHECK(r == expect);
    const Schedule s = ac_discrete(AcParams{64, 300, 10, 0.5, 1e-3, 0.0, 1e-3, 0.0});
    const auto rr = round_schedule(s.trades, 64);
    Qty sum = 0;
    for (std::size_t k = 0; k < rr.size(); ++k) {
        sum += rr[k];
        CHECK(std::fabs(static_cast<double>(rr[k]) - s.trades[k]) <= 1.0);
    }
    CHECK(sum == 64);
}
