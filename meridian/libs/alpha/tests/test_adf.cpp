// ADF: critical values, statsmodels agreement, the regression itself, power and error handling.
#include <qc/stats.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "meridian/alpha/adf.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/numerics/linalg.hpp"
#include "meridian/testing/soft.hpp"
#include "ref_adf.hpp"

using namespace meridian;
using meridian::alpha::Trend;
namespace mt = meridian::testing;

namespace {
Trend trend_of(char c) { return c == 'n' ? Trend::None : c == 'c' ? Trend::Const : Trend::ConstTrend; }
const std::vector<double>& series(const std::string& n) { return n == "rw" ? alpha_ref::rw : alpha_ref::ar_trend; }
}  // namespace

TEST_CASE("ADF asymptotic critical values [H] (MacKinnon 2010, rounded to 3 decimals in the published tables)") {
    // abs 1e-3: the values are published to three decimals; the coefficients are stored to five.
    struct Row { Trend t; double l, want; } rows[] = {
        {Trend::None, 0.05, -1.941},       {Trend::Const, 0.05, -2.862},  {Trend::ConstTrend, 0.05, -3.410},
        {Trend::None, 0.01, -2.566},       {Trend::Const, 0.01, -3.430},  {Trend::ConstTrend, 0.01, -3.958},
        {Trend::None, 0.10, -1.617},       {Trend::Const, 0.10, -2.567},  {Trend::ConstTrend, 0.10, -3.127}};
    for (const auto& r : rows) CHECK(qc::test::close(alpha::adf_critical(r.t, r.l, 0), r.want, 1e-3, 0.0, "asymptotic"));
    // The exact coefficients of research/03 section 1.1 (b_inf), which are the statsmodels values: abs 1e-5.
    CHECK(qc::test::close(alpha::adf_critical(Trend::ConstTrend, 0.05, 0), -3.41049, 1e-5));
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.05, 0), -2.86154, 1e-5));
    CHECK(qc::test::close(alpha::adf_critical(Trend::None, 0.05, 0), -1.94100, 1e-5));
}

TEST_CASE("ADF response surface at finite n equals the statsmodels mackinnoncrit literals") {
    using namespace alpha_ref;
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.05, 100), kCrit100c5, 1e-9));
    CHECK(qc::test::close(alpha::adf_critical(Trend::ConstTrend, 0.01, 100), kCrit100ct1, 1e-9));
    CHECK(qc::test::close(alpha::adf_critical(Trend::None, 0.10, 250), kCrit250n10, 1e-9));
    CHECK(qc::test::close(alpha::adf_critical(Trend::Const, 0.05, 80, 2), kCrit80EgC5, 1e-9));
    CHECK_THROWS_AS((void)alpha::adf_critical(Trend::Const, 0.07, 100), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::adf_critical(Trend::None, 0.05, 100, 2), std::invalid_argument);  // no 'n' surface for N > 1
    CHECK_THROWS_AS((void)alpha::adf_critical(Trend::Const, 0.05, 100, 7), std::invalid_argument);
    // the surface is monotone in n: smaller samples have more negative critical values
    CHECK(alpha::adf_critical(Trend::Const, 0.05, 30) < alpha::adf_critical(Trend::Const, 0.05, 300));
}

TEST_CASE("ADF agrees with statsmodels adfuller (fixed lags, AIC and BIC selection)") {
    int n_ok = 0;
    for (const auto& r : alpha_ref::kAdf) {
        const auto& y = series(r.series);
        const Trend tr = trend_of(r.trend);
        const alpha::AdfResult a = r.ic == 'f' ? alpha::adf_fixed(y, tr, r.maxlag) : alpha::adf(y, tr, r.maxlag, r.ic == 'a');
        const std::string what = std::string(r.series) + "/" + r.trend + "/" + std::to_string(r.maxlag) + r.ic;
        // abs 1e-8: both sides are double-precision least squares on the same 100-point design
        CHECK_MESSAGE(qc::test::close(a.stat, r.stat, 1e-8, 0.0, what.c_str()), what);
        CHECK_MESSAGE(qc::test::close(a.pvalue_approx, r.p, 1e-8, 0.0, what.c_str()), what);
        CHECK_MESSAGE(a.lags == r.lag, what);
        CHECK_MESSAGE(a.nobs == r.nobs, what);
        CHECK(qc::test::close(a.crit1, r.c1, 1e-8));
        CHECK(qc::test::close(a.crit5, r.c5, 1e-8));
        CHECK(qc::test::close(a.crit10, r.c10, 1e-8));
        ++n_ok;
    }
    CHECK(n_ok == 24);
}

TEST_CASE("ADF statistic equals an independent OLS t-ratio (qc::ols)") {
    // lags = 0, constant: dy_t = a + g y_{t-1} is a simple regression, so qc::ols is the independent implementation.
    const auto& y = alpha_ref::rw;
    std::vector<double> x(y.begin(), y.end() - 1), dy;
    for (std::size_t t = 1; t < y.size(); ++t) dy.push_back(y[t] - y[t - 1]);
    const auto o = qc::ols(x, dy);
    CHECK(qc::test::close(alpha::adf_fixed(y, Trend::Const, 0).stat, o.slope / o.se_slope, 1e-10));  // abs 1e-10: same arithmetic up to rounding
    // lags = 2 by Frisch-Waugh: residualise dy_t and y_{t-1} on the two lagged differences (and a constant) with
    // simple regressions in turn is not possible, so project on the lagged differences one at a time via normal equations.
    const int p = 2;
    const std::size_t m = y.size() - 1 - p;
    std::vector<std::vector<double>> Z(p + 1, std::vector<double>(m, 1.0));  // [const, d1, d2]
    std::vector<double> lhs(m), lag(m);
    for (std::size_t r = 0; r < m; ++r) {
        const std::size_t t = r + p + 1;
        lhs[r] = y[t] - y[t - 1], lag[r] = y[t - 1];
        for (int i = 1; i <= p; ++i) Z[i][r] = y[t - i] - y[t - i - 1];
    }
    // Gram-Schmidt on Z (independent of the Householder code), then residualise.
    std::vector<std::vector<double>> Q;
    for (auto& z : Z) {
        std::vector<double> v = z;
        for (const auto& q : Q) {
            double d = 0, qq = 0;
            for (std::size_t r = 0; r < m; ++r) d += v[r] * q[r], qq += q[r] * q[r];
            for (std::size_t r = 0; r < m; ++r) v[r] -= d / qq * q[r];
        }
        Q.push_back(v);
    }
    auto resid = [&](std::vector<double> v) {
        for (const auto& q : Q) {
            double d = 0, qq = 0;
            for (std::size_t r = 0; r < m; ++r) d += v[r] * q[r], qq += q[r] * q[r];
            for (std::size_t r = 0; r < m; ++r) v[r] -= d / qq * q[r];
        }
        return v;
    };
    const auto o2 = qc::ols(resid(lag), resid(lhs));  // slope of the FWL regression is the coefficient on y_{t-1}
    // se differs by the degrees of freedom: FWL's simple regression has m - 2 dof, the full one m - (p + 2).
    const double t_fwl = o2.slope / o2.se_slope * std::sqrt(static_cast<double>(m - (p + 2)) / static_cast<double>(m - 2));
    CHECK(qc::test::close(alpha::adf_fixed(y, Trend::Const, p).stat, t_fwl, 1e-8));  // abs 1e-8: Gram-Schmidt is less accurate than QR
}

TEST_CASE("ADF power: AR(1) phi = 0.9, n = 1000 rejects at 5% in more than 90% of 200 seeds") {
    int rej = 0;
    for (int s = 0; s < 200; ++s) {
        auto rng = core::make_stream(11, static_cast<std::uint64_t>(s), core::RngPurpose::TestData);
        std::vector<double> y(1000);
        double v = 0.0;
        for (double& e : y) e = (v = 0.9 * v + rng.normal());
        const auto a = alpha::adf(y, Trend::Const);
        rej += a.stat < a.crit5;
    }
    std::printf("adf power AR(1) 0.9, n = 1000: %.3f\n", rej / 200.0);
    CHECK(rej > 180);  // the true power is about 1 (t about -9 at this phi and n), so a wide margin
}

TEST_CASE("ADF: unit root behaves, misc") {
    auto rng = core::make_stream(5, 0, core::RngPurpose::TestData);
    std::vector<double> rw(400);
    double v = 0.0;
    for (double& e : rw) e = (v += rng.normal());
    const auto a = alpha::adf(rw, Trend::Const);
    CHECK(a.pvalue_approx >= 0.0);
    CHECK(a.pvalue_approx <= 1.0);
    CHECK(a.crit1 < a.crit5);
    CHECK(a.crit5 < a.crit10);
    CHECK(alpha::adf_pvalue(-50.0, Trend::Const) == 0.0);
    CHECK(alpha::adf_pvalue(5.0, Trend::Const) == 1.0);
    // monotone in the statistic
    double prev = 0.0;
    for (double s = -6.0; s <= 0.5; s += 0.25) {
        const double p = alpha::adf_pvalue(s, Trend::Const);
        CHECK(p >= prev - 1e-12);
        prev = p;
    }
    // the asymptotic 5% critical value has p-value about 5% (MacKinnon 1994 and 2010 agree to a few thousandths)
    mt::soft_near("soft_adf_p_at_crit5", alpha::adf_pvalue(-2.86154, Trend::Const), 0.05, 0.01);
    CHECK_THROWS_AS((void)alpha::adf(std::vector<double>(10, 1.0), Trend::Const), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::adf_fixed(rw, Trend::Const, -1), std::invalid_argument);
    std::vector<double> bad = rw;
    bad[3] = std::nan("");
    CHECK_THROWS_AS((void)alpha::adf(bad, Trend::Const), std::invalid_argument);
}
