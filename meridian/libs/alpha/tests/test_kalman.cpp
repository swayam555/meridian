// Kalman hedge: a hand calculation, the delta -> 0 limit (OLS), PSD / positivity, likelihood, tracking.
#include <qc/stats.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/kalman.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace mt = meridian::testing;

TEST_CASE("Kalman: two-step hand calculation (delta = 0.01, R = 0.5, P0 = I) matches exact rational arithmetic") {
    // Reference computed with python fractions (exact), rounded once to double; abs 1e-12.
    alpha::KalmanHedge k(0.01, 0.5, 1.0);
    k.update(3.0, 2.0);
    CHECK(qc::test::close(k.innovation(), 3.0, 1e-12));
    CHECK(qc::test::close(k.innovation_var(), 5.55050505050505, 1e-12));
    CHECK(qc::test::close(k.alpha(), 0.545950864422202, 1e-12));
    CHECK(qc::test::close(k.beta(), 1.091901728844404, 1e-12));
    k.update(5.0, 4.0);
    CHECK(qc::test::close(k.innovation(), 0.08644222020018198, 1e-12));
    CHECK(qc::test::close(k.innovation_var(), 2.9538653137379254, 1e-12));
    CHECK(qc::test::close(k.alpha(), 0.5273917298181144, 1e-12));
    CHECK(qc::test::close(k.beta(), 1.1144940546107687, 1e-12));
    k.update(2.0, 1.0);
    CHECK(qc::test::close(k.innovation(), 0.3581142155711167, 1e-12));
    CHECK(qc::test::close(k.innovation_var(), 0.8997791241349171, 1e-12));
    CHECK(qc::test::close(k.alpha(), 0.7297470909168375, 1e-12));
    CHECK(qc::test::close(k.beta(), 1.0712517287015761, 1e-12));
    CHECK(k.steps() == 3);
    CHECK(qc::test::close(k.zscore(), 0.3581142155711167 / std::sqrt(0.8997791241349171), 1e-12));
}

TEST_CASE("Kalman: delta -> 0 with a long sample converges to the full-sample OLS beta") {
    auto rng = core::make_stream(5, 0, core::RngPurpose::TestData);
    std::vector<double> x, y;
    double w = 0.0;
    for (int i = 0; i < 5000; ++i) {
        w += rng.normal();
        x.push_back(w), y.push_back(2.0 + 1.5 * w + 0.5 * rng.normal());
    }
    alpha::KalmanHedge k(1e-12, 0.25, 1e6);
    for (std::size_t i = 0; i < x.size(); ++i) k.update(y[i], x[i]);
    const auto o = qc::ols(x, y);
    CHECK(qc::test::close(k.beta(), o.slope, 1e-3));   // abs 1e-3 (WORKPLAN); the actual gap is about 1e-9 (the prior 1/p0)
    CHECK(qc::test::close(k.alpha(), o.intercept, 1e-3));
    CHECK(qc::test::close(k.beta(), 1.5, 4.0 * o.se_slope + 1e-3));
}

TEST_CASE("Kalman: innovation variance is at least R, the log-likelihood is the sum of the Gaussian terms, reset works") {
    auto rng = core::make_stream(6, 0, core::RngPurpose::TestData);
    alpha::KalmanHedge k(1e-3, 0.7, 10.0);
    double ll = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const double x = 3.0 * rng.normal(), y = 1.0 + 0.8 * x + rng.normal();
        k.update(y, x);
        CHECK(k.innovation_var() >= 0.7);  // S = H P H' + R with P PSD
        CHECK(std::isfinite(k.beta()));
        ll -= 0.5 * (std::log(2.0 * std::numbers::pi * k.innovation_var()) + k.innovation() * k.innovation() / k.innovation_var());
    }
    CHECK(qc::test::close(k.log_likelihood(), ll, 1e-9, 1e-12));
    CHECK(qc::test::close(k.beta(), 0.8, 0.05));
    k.reset(0.0, 5.0, 1e-9, 1e-9);
    CHECK(k.beta() == 5.0);
    CHECK_THROWS_AS(alpha::KalmanHedge(1.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(alpha::KalmanHedge(0.1, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(alpha::KalmanHedge(-0.1, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(k.reset(0, 0, 0.0, 1.0), std::invalid_argument);
}

TEST_CASE("Kalman: tracks a drifting beta better than a rolling OLS; standardised innovations are white-ish (soft)") {
    auto rng = core::make_stream(9, 0, core::RngPurpose::TestData);
    const int n = 4000, win = 100;
    const double sq = 0.01, r = 0.25;  // state step sd, observation variance
    std::vector<double> x(n), y(n), beta(n);
    double b = 1.0;
    for (int i = 0; i < n; ++i) {
        b += sq * rng.normal();
        beta[static_cast<std::size_t>(i)] = b;
        x[static_cast<std::size_t>(i)] = rng.normal();
        y[static_cast<std::size_t>(i)] = b * x[static_cast<std::size_t>(i)] + std::sqrt(r) * rng.normal();
    }
    alpha::KalmanHedge k(sq * sq / (1.0 + sq * sq), r, 1.0);  // Q = delta / (1 - delta) = sq^2 (the alpha state has the same Q)
    double se_kf = 0.0, se_ols = 0.0, sz = 0.0, sz2 = 0.0;
    int cnt = 0;
    for (int i = 0; i < n; ++i) {
        k.update(y[static_cast<std::size_t>(i)], x[static_cast<std::size_t>(i)]);
        if (i >= 500) {
            const std::vector<double> xs(x.begin() + (i - win + 1), x.begin() + (i + 1)), ys(y.begin() + (i - win + 1), y.begin() + (i + 1));
            const double bo = qc::ols(xs, ys).slope;
            se_kf += std::pow(k.beta() - beta[static_cast<std::size_t>(i)], 2);
            se_ols += std::pow(bo - beta[static_cast<std::size_t>(i)], 2);
            sz += k.zscore(), sz2 += k.zscore() * k.zscore(), ++cnt;
        }
    }
    std::printf("Kalman tracking RMSE: filter %.4f, rolling OLS(100) %.4f; z mean %.3f var %.3f\n", std::sqrt(se_kf / cnt),
                std::sqrt(se_ols / cnt), sz / cnt, sz2 / cnt - std::pow(sz / cnt, 2));
    mt::soft_true("soft_kalman_beats_rolling_ols", se_kf < se_ols);
    CHECK(se_kf < 3.0 * se_ols);  // backstop: a gross bug would be far worse than a rolling window
    mt::soft_in("soft_kalman_z_variance", sz2 / cnt - std::pow(sz / cnt, 2), 0.95, 1.05);
    CHECK(sz2 / cnt - std::pow(sz / cnt, 2) > 0.5);
    CHECK(sz2 / cnt - std::pow(sz / cnt, 2) < 2.0);
}
