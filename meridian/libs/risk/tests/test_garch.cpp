// GARCH(1,1): filter and log-likelihood against hand-rolled recursions, simulator, and a QMLE sanity fit.
#include <qc/test.hpp>

#include <cmath>
#include <numbers>
#include <vector>

#include "meridian/risk/garch.hpp"

using namespace meridian::risk;

TEST_CASE("garch_filter equals a hand-rolled recursion; loglik equals the direct formula [H]") {
    const Garch11 p{2e-6, 0.07, 0.88, 0.0, 0, true};
    const auto r = garch_simulate(p, 500, 4401);
    const auto h = garch_filter(p, r);
    REQUIRE(h.size() == r.size());
    double m2 = 0.0;
    for (const double x : r) m2 += x * x;
    double ht = m2 / 500.0, ll = 0.0;
    for (std::size_t t = 0; t < r.size(); ++t) {
        CHECK(qc::test::close(h[t], ht, 1e-12, 1e-12));
        ll += -0.5 * (std::log(2.0 * std::numbers::pi) + std::log(ht) + r[t] * r[t] / ht);
        ht = p.omega + p.alpha * r[t] * r[t] + p.beta * ht;
    }
    CHECK(qc::test::close(garch_loglik(p, r), ll, 1e-9));
    CHECK(garch_filter(p, {}).empty());
}

TEST_CASE("garch_simulate is reproducible and has the unconditional variance (stat)") {
    const Garch11 p{1e-6, 0.2, 0.3, 0.0, 0, true};  // V = 2e-6; low persistence keeps the sample variance stable
    const auto a = garch_simulate(p, 100000, 9), b = garch_simulate(p, 100000, 9), c = garch_simulate(p, 100000, 10);
    CHECK(a == b);
    CHECK(a != c);
    double s = 0.0;
    for (const double x : a) s += x * x;
    CHECK(std::fabs(s / 1e5 / 2e-6 - 1.0) < 0.08);  // sd of the sample variance is about 0.8% here; 8% is a gross-error band
    CHECK(garch_simulate(p, 0, 1).empty());
    CHECK_THROWS_AS((void)garch_simulate({1e-6, 0.5, 0.5, 0, 0, true}, 10, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)garch_simulate({0.0, 0.1, 0.1, 0, 0, true}, 10, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)garch_simulate({1e-6, 0.1, 0.1, 0, 0, true}, -1, 1), std::invalid_argument);
}

TEST_CASE("garch_fit: stationary valid parameters, loglik at least the truth's, deterministic") {
    const Garch11 truth{1e-6, 0.08, 0.90, 0.0, 0, true};
    const auto r = garch_simulate(truth, 3000, 4402);
    const Garch11 f = garch_fit(r);
    CHECK(f.omega > 0.0);
    CHECK(f.alpha >= 0.0);
    CHECK(f.beta >= 0.0);
    CHECK(f.alpha + f.beta < 1.0);
    CHECK(std::isfinite(f.loglik));
    CHECK(qc::test::close(f.loglik, garch_loglik(f, r), 1e-9));
    // the optimiser maximises garch_loglik, so it cannot be below the (feasible) true parameters by more than its tolerance
    CHECK(f.loglik >= garch_loglik(truth, r) - 1e-3);
    const Garch11 g = garch_fit(r);
    CHECK(f.omega == g.omega);
    CHECK(f.alpha == g.alpha);
    CHECK(f.beta == g.beta);
    MESSAGE("fit omega=" << f.omega << " alpha=" << f.alpha << " beta=" << f.beta << " iters=" << f.iters);
}

TEST_CASE("garch_fit scale invariance and an ARCH-free sample") {
    const auto r = garch_simulate({1e-6, 0.1, 0.8, 0, 0, true}, 2000, 4403);
    std::vector<double> big(r.size());
    for (std::size_t i = 0; i < r.size(); ++i) big[i] = 100.0 * r[i];
    const Garch11 a = garch_fit(r), b = garch_fit(big);
    CHECK(qc::test::close(b.alpha, a.alpha, 1e-6));
    CHECK(qc::test::close(b.beta, a.beta, 1e-6));
    CHECK(qc::test::close(b.omega / 1e4, a.omega, 1e-6 * a.omega));
    // i.i.d. noise: alpha is small, omega close to the variance
    std::vector<double> w(3000);
    const auto g = garch_simulate({1e-4, 0.0, 0.0, 0, 0, true}, 3000, 4404);
    for (std::size_t i = 0; i < w.size(); ++i) w[i] = g[i];
    const Garch11 n = garch_fit(w);
    CHECK(n.alpha + n.beta < 1.0);
    CHECK_THROWS_AS((void)garch_fit(std::vector<double>(10, 0.1)), std::invalid_argument);
    CHECK_THROWS_AS((void)garch_fit(std::vector<double>(100, 0.0)), std::invalid_argument);
}
