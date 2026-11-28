// POT / GPD and Hill: closed forms, exact-GPD samples, Pareto samples.
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/quadrature.hpp"
#include "meridian/risk/evt.hpp"

using namespace meridian::risk;

namespace {
// GPD(xi, beta) by inversion, shifted by u0.
std::vector<double> gpd_sample(qc::RngStream& rng, int n, double xi, double beta, double u0) {
    std::vector<double> x(static_cast<std::size_t>(n));
    for (double& v : x) {
        const double u = rng.uniform();
        v = u0 + (std::fabs(xi) < 1e-12 ? -beta * std::log(u) : beta / xi * (std::pow(u, -xi) - 1.0));
    }
    return x;
}
}  // namespace

TEST_CASE("pot_var_es closed form [H]: tail identity and the ES integral") {
    const GpdFit f{0.25, 1.0, 2.0, 50, 1000};
    const auto v = pot_var_es(f, 0.99);
    const double tail = 1000.0 / 50.0 * 0.01;
    CHECK(qc::test::close(v.var, 2.0 + 4.0 * (std::pow(tail, -0.25) - 1.0), 1e-12));
    // survival at VaR: (Nu/n) (1 + xi (VaR - u)/beta)^(-1/xi) = 1 - c
    CHECK(qc::test::close(0.05 * std::pow(1.0 + 0.25 * (v.var - 2.0), -4.0), 0.01, 1e-12));
    // ES = (1/(1-c)) int_c^1 VaR(p) dp, with t = 1 - p
    const double integral = meridian::numerics::integrate_adaptive(
        [&](double t) { return 2.0 + 4.0 * (std::pow(20.0 * t, -0.25) - 1.0); }, 1e-14, 0.01, 1e-12);
    CHECK(qc::test::close(v.es, integral / 0.01, 1e-5, 1e-6));  // integrable t^{-1/4} endpoint singularity limits the quadrature
    const GpdFit e{0.0, 0.5, 1.0, 100, 1000};  // exponential tail: ES = VaR + beta
    const auto ve = pot_var_es(e, 0.995);
    CHECK(qc::test::close(ve.var, 1.0 - 0.5 * std::log(10.0 * 0.005), 1e-12));
    CHECK(qc::test::close(ve.es, ve.var + 0.5, 1e-12));
    CHECK(std::isinf(pot_var_es({1.2, 1.0, 2.0, 50, 1000}, 0.99).es));
    CHECK_THROWS_AS((void)pot_var_es(f, 0.9), std::invalid_argument);  // 0.9 is below the threshold quantile 0.95
}

TEST_CASE("pot_fit on an exact GPD sample (stat, 4 se)") {
    qc::RngStream rng(4601, 1, 10);
    const double xi = 0.2, beta = 1.0;
    const auto x = gpd_sample(rng, 20000, xi, beta, 0.0);  // excesses over any threshold are GPD(xi, beta + xi u)
    const auto f = pot_fit(x, 0.5);
    const double m = static_cast<double>(f.n_exceed);
    const double u = f.threshold;
    CHECK(f.n_exceed == 10000);  // type-7 median of an even n lies between the two middle values: the upper half exceeds
    const double beta_u = beta + xi * u;
    const double se_xi = (1.0 + xi) / std::sqrt(m), se_beta = beta_u * std::sqrt(2.0 * (1.0 + xi)) / std::sqrt(m);  // Hosking-Wallis asymptotics
    CHECK(std::fabs(f.xi - xi) <= 4.0 * se_xi);
    CHECK(std::fabs(f.beta - beta_u) <= 4.0 * se_beta);
    MESSAGE("xi " << f.xi << " (se " << se_xi << "), beta " << f.beta << " vs " << beta_u << ", u " << u);
    const auto pw = pot_pwm(x, 0.5);
    CHECK(std::fabs(pw.xi - xi) <= 6.0 * se_xi);  // PWM is less efficient; gross-error band only
    // exponential sample: xi near 0
    qc::RngStream r2(4602, 1, 10);
    const auto ex = gpd_sample(r2, 20000, 0.0, 1.0, 0.0);
    const auto fe = pot_fit(ex, 0.5);
    CHECK(std::fabs(fe.xi) <= 4.0 / std::sqrt(static_cast<double>(fe.n_exceed)));
    // a bounded tail (xi < 0): uniform losses give xi = -1
    qc::RngStream r3(4603, 1, 10);
    std::vector<double> un(20000);
    for (double& v : un) v = r3.uniform();
    const auto fu = pot_fit(un, 0.9);
    CHECK(fu.xi < -0.8);
    CHECK(fu.xi > -1.2);
}

TEST_CASE("pot_fit maximises the likelihood: no worse than the PWM start") {
    qc::RngStream rng(4604, 1, 10);
    const auto x = gpd_sample(rng, 4000, 0.3, 2.0, 5.0);
    const auto mle = pot_fit(x, 0.9), pw = pot_pwm(x, 0.9);
    std::vector<double> y;
    for (const double v : x) {
        if (v > mle.threshold) y.push_back(v - mle.threshold);
    }
    const auto ll = [&](const GpdFit& g) {
        if (g.beta <= 0.0) return -1e300;
        double s = -static_cast<double>(y.size()) * std::log(g.beta);
        for (const double v : y) {
            const double t = 1.0 + g.xi * v / g.beta;
            if (t <= 0.0) return -1e300;
            s -= (1.0 + 1.0 / g.xi) * std::log(t);
        }
        return s;
    };
    CHECK(ll(mle) >= ll(pw) - 1e-9);
    CHECK(mle.n_exceed == pw.n_exceed);
    CHECK(mle.n == 4000);
}

TEST_CASE("pot_fit input validation") {
    std::vector<double> few(100, 1.0);
    CHECK_THROWS_AS((void)pot_fit(few, 0.95), std::invalid_argument);
    CHECK_THROWS_AS((void)pot_fit({}, 0.95), std::invalid_argument);
    CHECK_THROWS_AS((void)pot_fit(few, 1.0), std::invalid_argument);
}

TEST_CASE("Hill estimator [H]: exact small case and Pareto alpha = 3 (stat)") {
    CHECK(qc::test::close(hill_estimator(std::vector<double>{1, 2, 4, 8}, 2), 1.5 * std::log(2.0), 1e-15));
    CHECK(qc::test::close(hill_estimator(std::vector<double>{8, 1, 4, 2}, 3), (std::log(8) + std::log(4) + std::log(2)) / 3 - std::log(1.0), 1e-15));
    qc::RngStream rng(4605, 1, 10);
    std::vector<double> x(100000);
    for (double& v : x) v = std::pow(rng.uniform(), -1.0 / 3.0);  // Pareto(alpha = 3, x_m = 1)
    const double h = hill_estimator(x, 1000);
    CHECK(std::fabs(h - 1.0 / 3.0) <= 0.05);  // sd about xi/sqrt(k) = 0.0105
    MESSAGE("Hill(k=1000) = " << h);
    CHECK_THROWS_AS((void)hill_estimator(x, 0), std::invalid_argument);
    CHECK_THROWS_AS((void)hill_estimator(std::vector<double>{1, 2}, 2), std::invalid_argument);
    CHECK_THROWS_AS((void)hill_estimator(std::vector<double>{-1, -2, -3}, 1), std::invalid_argument);
}
