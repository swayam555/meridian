// Engle-Granger: critical values, statsmodels agreement, detection power and size.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/testing/soft.hpp"
#include "ref_adf.hpp"

using namespace meridian;
using meridian::alpha::Trend;
namespace mt = meridian::testing;

namespace {
struct Pair { std::vector<double> y, x; };
// x random walk with unit steps, y = 2 + beta x + s, s an OU spread with stationary sd 1 and rate theta per unit time dt.
Pair coint_pair(std::uint64_t seed, int n, double beta, double theta, double dt) {
    auto rng = core::make_stream(seed, 0, core::RngPurpose::TestData);
    auto rs = core::make_stream(seed, 1, core::RngPurpose::TestData);
    Pair p;
    p.x.resize(static_cast<std::size_t>(n));
    double w = 0.0;
    for (double& v : p.x) v = (w += rng.normal());
    const auto s = alpha::ou_simulate(theta, 0.0, std::sqrt(2.0 * theta), dt, n, rs);
    p.y.resize(p.x.size());
    for (std::size_t i = 0; i < p.x.size(); ++i) p.y[i] = 2.0 + beta * p.x[i] + s[i];
    return p;
}
Pair independent_walks(std::uint64_t seed, int n) {
    auto r1 = core::make_stream(seed, 0, core::RngPurpose::TestData);
    auto r2 = core::make_stream(seed, 1, core::RngPurpose::TestData);
    Pair p;
    p.x.resize(static_cast<std::size_t>(n)), p.y.resize(p.x.size());
    double a = 0, b = 0;
    for (std::size_t i = 0; i < p.x.size(); ++i) p.x[i] = (a += r1.normal()), p.y[i] = (b += r2.normal());
    return p;
}
}  // namespace

TEST_CASE("EG asymptotic critical values [H]: 2 variables, constant") {
    // abs 0.01: tables differ by source in the second decimal (WORKPLAN); MacKinnon (2010) gives -3.33613
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.05, 0, 2), -3.34, 0.01));
    // research/03 section 1.2 (verified against statsmodels tau_c_2010), abs 1e-3 (3 decimals)
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.01, 0, 2), -3.896, 1e-3));
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.10, 0, 2), -3.044, 1e-3));
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.05, 0, 3), -3.741, 1e-3));
    CHECK(qc::test::close(alpha::adf_critical(Trend::ConstTrend, 0.05, 0, 2), -3.781, 1e-3));
    // more variables, harder test
    CHECK(alpha::adf_critical(Trend::Const, 0.05, 0, 3) < alpha::adf_critical(Trend::Const, 0.05, 0, 2));
    CHECK(alpha::adf_critical(Trend::Const, 0.05, 0, 2) < alpha::adf_critical(Trend::Const, 0.05, 0, 1));
}

TEST_CASE("EG agrees with statsmodels coint (constant, AIC, max lag 13)") {
    using namespace alpha_ref;
    const auto r = alpha::engle_granger(eg_y, eg_x);
    CHECK(qc::test::close(r.alpha, kEgAlpha, 1e-9));  // OLS in double precision on 150 points
    CHECK(qc::test::close(r.beta, kEgBeta, 1e-9));
    CHECK(qc::test::close(r.resid_adf.stat, kEgStat, 1e-8));
    CHECK(r.resid_adf.lags == kEgLag);
    CHECK(r.resid_adf.nobs == kEgNobs);
    CHECK(qc::test::close(r.resid_adf.pvalue_approx, kEgP, 1e-8));
    CHECK(qc::test::close(r.resid_adf.crit1, kEgC1, 1e-8));
    CHECK(qc::test::close(r.crit5, kEgC5, 1e-8));
    CHECK(qc::test::close(r.resid_adf.crit10, kEgC10, 1e-8));
    CHECK(r.resid.size() == eg_y.size());
    CHECK_THROWS_AS((void)alpha::engle_granger(std::vector<double>(10, 1.0), std::vector<double>(10, 2.0)), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::engle_granger(std::vector<double>(40, 1.0), std::vector<double>(41, 2.0)), std::invalid_argument);
}

TEST_CASE("EG detection: cointegrated pair (beta 1.5, OU theta = 5/yr, daily) rejects; independent walks reject < 10%") {
    // n = 5000 days (about 20 years): the spread's AR(1) coefficient is exp(-5/252) = 0.980, so the ADF t-ratio is about -7,
    // far below the -3.34 line; WORKPLAN fixes theta but not n, and n = 2000 is printed below for information.
    const int reps = 100;
    int rej = 0, rej2000 = 0;
    double bias = 0.0;
    for (int s = 0; s < reps; ++s) {
        const Pair p = coint_pair(100 + static_cast<std::uint64_t>(s), 5000, 1.5, 5.0, 1.0 / 252);
        const auto r = alpha::engle_granger(p.y, p.x);
        rej += r.resid_adf.stat < r.crit5;
        bias += r.beta - 1.5;
        const Pair q = coint_pair(300 + static_cast<std::uint64_t>(s), 2000, 1.5, 5.0, 1.0 / 252);
        const auto r2 = alpha::engle_granger(q.y, q.x);
        rej2000 += r2.resid_adf.stat < r2.crit5;
    }
    std::printf("EG power, theta = 5/yr: n = 5000 -> %.2f, n = 2000 -> %.2f; mean beta error %.4f\n", rej / 100.0,
                rej2000 / 100.0, bias / reps);
    CHECK(rej >= 98);  // power is about 1 here; a wide backstop for a gross bug
    CHECK(std::fabs(bias / reps) < 0.02);  // abs 0.02: beta_hat has se about 0.005 (RW x, spread correlation time 100 steps), 4 se
    // TESTPLAN I-7 design: spread half-life 5 days, n = 2000 -> statistic far below the line
    int rej_i7 = 0;
    for (int s = 0; s < 100; ++s) {
        const Pair p = coint_pair(500 + static_cast<std::uint64_t>(s), 2000, 1.5, std::log(2.0) / 5.0 * 252.0, 1.0 / 252);
        const auto r = alpha::engle_granger(p.y, p.x);
        rej_i7 += r.resid_adf.stat < r.crit5;
    }
    CHECK(rej_i7 == 100);  // t about -11
    int fp = 0;
    for (int s = 0; s < 500; ++s) {
        const Pair p = independent_walks(1000 + static_cast<std::uint64_t>(s), 500);
        const auto r = alpha::engle_granger(p.y, p.x);
        fp += r.resid_adf.stat < r.crit5;
    }
    std::printf("EG false-positive rate on independent walks (n = 500, 500 seeds): %.3f\n", fp / 500.0);
    CHECK(fp < 50);  // < 10% (WORKPLAN); nominal 5% +- 1 se 1%
    mt::soft_in("soft_eg_size", fp / 500.0, 0.02, 0.09);
}

TEST_CASE("EG is not symmetric in (y, x) but both orderings reject for a cointegrated pair") {
    const Pair p = coint_pair(7, 3000, 1.5, 5.0, 1.0 / 252);
    const auto a = alpha::engle_granger(p.y, p.x), b = alpha::engle_granger(p.x, p.y);
    CHECK(a.resid_adf.stat < a.crit5);
    CHECK(b.resid_adf.stat < b.crit5);
    CHECK(std::fabs(a.beta * b.beta - 1.0) < 0.05);  // beta_yx * beta_xy = R^2, near 1 when the spread is small
    CHECK(a.resid_adf.stat != b.resid_adf.stat);
}
