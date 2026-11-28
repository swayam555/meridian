// VaR / ES: closed forms [H], t quantiles [H], historical vs type 7 (D-17), Cornish-Fisher, historical vs parametric (stat).
#include <qc/test.hpp>

#include <cmath>
#include <numbers>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/quadrature.hpp"
#include "meridian/numerics/quantile.hpp"
#include "meridian/numerics/special.hpp"
#include "meridian/risk/var.hpp"

using namespace meridian::risk;

namespace {
double phi(double x) { return std::exp(-0.5 * x * x) / std::sqrt(2.0 * std::numbers::pi); }
}  // namespace

TEST_CASE("normal VaR and ES [H]") {
    const auto v = normal_param(0.0, 1.0, 0.99);
    CHECK(qc::test::close(v.var, 2.326347874, 1e-8));
    CHECK(qc::test::close(v.es, 2.665214220, 1e-8));
    const auto w = normal_param(0.1, 2.0, 0.975);  // location and scale: loss = -mu + sigma z
    CHECK(qc::test::close(w.var, -0.1 + 2.0 * 1.959963985, 1e-8));
    CHECK(qc::test::close(w.es, -0.1 + 2.0 * phi(1.959963985) / 0.025, 1e-8));
    CHECK(w.es > w.var);
    CHECK_THROWS_AS((void)normal_param(0, 1, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)normal_param(0, -1, 0.9), std::invalid_argument);
}

TEST_CASE("Student-t quantiles [H] and ES against numerical integration") {
    CHECK(qc::test::close(student_t_param(0.0, 1.0, 4.0, 0.99).var, 3.746947, 1e-6));
    CHECK(qc::test::close(student_t_param(0.0, 1.0, 4.0, 0.999).var, 7.173182, 1e-6));
    // ES(t4, 0.99) = (1/0.01) int_t^inf x f(x) dx with f(x) = 3/8 (1 + x^2/4)^(-5/2): independent quadrature.
    const double t = 3.746947;
    const auto tail = meridian::numerics::integrate_semi_infinite(
        [](double x) { return x * 0.375 * std::pow(1.0 + 0.25 * x * x, -2.5); }, t, 1e-13);
    CHECK(qc::test::close(student_t_param(0.0, 1.0, 4.0, 0.99).es, tail / 0.01, 1e-5));  // t quoted to 6 decimals
    const auto s = student_t_param(0.5, 2.0, 4.0, 0.99);
    CHECK(qc::test::close(s.var, -0.5 + 2.0 * 3.746947, 2e-6));
    CHECK_THROWS_AS((void)student_t_param(0, 1, 1.0, 0.9), std::invalid_argument);
}

TEST_CASE("historical VaR equals numerics::quantile_type7 on 100 samples (D-17) [H]") {
    qc::RngStream rng(4201, 0, 10);
    for (int s = 0; s < 100; ++s) {
        const int n = 20 + static_cast<int>(rng.uniform_int(0, 400));
        std::vector<double> pnl(static_cast<std::size_t>(n)), loss(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            pnl[static_cast<std::size_t>(i)] = rng.normal();
            loss[static_cast<std::size_t>(i)] = -pnl[static_cast<std::size_t>(i)];
        }
        const double c = (s % 3 == 0) ? 0.95 : (s % 3 == 1) ? 0.99 : 0.975;
        const auto h = historical(pnl, c);
        CHECK(h.var == meridian::numerics::quantile_type7(loss, c));
        double sum = 0.0;
        int k = 0;
        for (const double l : loss) {
            if (l >= h.var) {
                sum += l;
                ++k;
            }
        }
        CHECK(h.es == sum / k);
        CHECK(h.es >= h.var);
    }
}

TEST_CASE("historical VaR on hand-computed samples") {
    std::vector<double> pnl;
    for (int i = 1; i <= 10; ++i) pnl.push_back(-static_cast<double>(i));  // losses 1..10
    auto h = historical(pnl, 0.9);                                         // h = 9 * 0.9 = 8.1 -> 9.1
    CHECK(qc::test::close(h.var, 9.1, 1e-14));
    CHECK(qc::test::close(h.es, 10.0, 1e-14));
    pnl.clear();
    for (int i = 100; i >= 1; --i) pnl.push_back(-static_cast<double>(i));  // unsorted order is irrelevant
    h = historical(pnl, 0.95);                                              // h = 99 * 0.95 = 94.05 -> 95.05
    CHECK(qc::test::close(h.var, 95.05, 1e-12));
    CHECK(qc::test::close(h.es, 98.0, 1e-12));                              // mean of 96..100
    CHECK_THROWS_AS((void)historical({}, 0.99), std::invalid_argument);
    CHECK_THROWS_AS((void)historical(pnl, 0.0), std::invalid_argument);
    CHECK(historical(std::vector<double>{-3.0}, 0.99).var == 3.0);
    CHECK(historical(std::vector<double>{2.0, 4.0}, 0.5).var == -3.0);  // profits give a negative VaR
}

TEST_CASE("Cornish-Fisher") {
    const auto n = normal_param(0.0, 1.0, 0.99);
    const auto c0 = cornish_fisher(0.0, 1.0, 0.0, 0.0, 0.99);
    CHECK(qc::test::close(c0.var, n.var, 1e-12));
    CHECK(qc::test::close(c0.es, n.es, 1e-12));
    // z_cf at z = 2.326347874, S = -0.5, K = 1 from the formula, evaluated by hand in the test
    const double z = 2.326347874;
    const double zcf = z + (z * z - 1) * -0.5 / 6 + (z * z * z - 3 * z) * 1.0 / 24 - (2 * z * z * z - 5 * z) * 0.25 / 36;
    const auto c1 = cornish_fisher(0.0, 1.0, -0.5, 1.0, 0.99);
    CHECK(qc::test::close(c1.var, zcf, 1e-8));
    // ES = (1/(1-c)) int_z^inf z_cf(x) phi(x) dx by independent quadrature
    const auto tail = meridian::numerics::integrate_semi_infinite(
        [&](double x) {
            const double v = x + (x * x - 1) * -0.5 / 6 + (x * x * x - 3 * x) / 24 - (2 * x * x * x - 5 * x) * 0.25 / 36;
            return v * phi(x);
        },
        z, 1e-13);
    CHECK(qc::test::close(c1.es, tail / 0.01, 1e-7));
    const auto c2 = cornish_fisher(0.2, 3.0, 0.3, 2.0, 0.975);
    CHECK(c2.es > c2.var);
    CHECK(qc::test::close(cornish_fisher(0.2, 3.0, 0.0, 0.0, 0.975).var, normal_param(0.2, 3.0, 0.975).var, 1e-12));
}

TEST_CASE("historical VaR(0.99) of 1e6 normal draws is within 0.01 of 2.3263 (stat)") {
    qc::RngStream rng(4202, 0, 10);
    std::vector<double> pnl(1000000);
    for (double& x : pnl) x = rng.normal();
    const auto h = historical(pnl, 0.99);
    CHECK(qc::test::close(h.var, 2.3263, 0.01));  // sampling sd about 0.0037, so 0.01 is 2.7 sd
    MESSAGE("hist VaR " << h.var << " ES " << h.es << " (normal ES 2.6652)");
}
