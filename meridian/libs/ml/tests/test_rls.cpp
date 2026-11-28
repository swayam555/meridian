// Recursive least squares: batch limit and tracking.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

using namespace meridian::ml;

TEST_CASE("RLS with forgetting 1 and delta = 1e6 converges to OLS on 1e4 rows") {
    constexpr int n = 10000, p = 4;
    qc::RngStream rng(31, 0, 10);
    Mat X(n, p);
    Vec y(n);
    const double beta[p] = {1.0, -2.0, 0.5, 3.0};
    Rls rls(p, 1.0, 1e6);
    for (int i = 0; i < n; ++i) {
        double t = 0;
        for (int j = 0; j < p; ++j) {
            X(i, j) = rng.normal() + (j == 0 ? 1.0 : 0.0);
            t += beta[j] * X(i, j);
        }
        y[static_cast<std::size_t>(i)] = t + 0.5 * rng.normal();
        rls.update(std::span<const double>(&X.a[static_cast<std::size_t>(i * p)], p), y[static_cast<std::size_t>(i)]);
    }
    const Vec ols = meridian::numerics::lstsq(X, y);
    // abs 1e-6: RLS = ridge with penalty 1/delta = 1e-6 on w, whose bias is about 1e-6 / n ~ 1e-10 per unit weight;
    // the remaining slack covers 1e4 rank-one updates of P.
    for (int j = 0; j < p; ++j) CHECK(qc::test::close(rls.w()[static_cast<std::size_t>(j)], ols[static_cast<std::size_t>(j)], 1e-6));
}

TEST_CASE("RLS P stays symmetric and forgetting tracks a parameter jump") {
    constexpr int n = 4000, p = 2;
    qc::RngStream rng(32, 0, 10);
    Rls rls(p, 0.98, 1e3);
    for (int i = 0; i < n; ++i) {
        const double x[p] = {1.0, rng.normal()};
        const double b1 = i < n / 2 ? 2.0 : -1.0;
        rls.update(x, 0.5 + b1 * x[1] + 0.1 * rng.normal());
    }
    // Effective memory 1/(1-0.98) = 50 samples, noise 0.1: se of each weight ~ 0.02; margin 0.15 is a loose band.
    CHECK(std::fabs(rls.w()[0] - 0.5) < 0.15);
    CHECK(std::fabs(rls.w()[1] + 1.0) < 0.15);
    CHECK(rls.P()(0, 1) == rls.P()(1, 0));
}

TEST_CASE("RLS validation") {
    CHECK_THROWS_AS((void)Rls(0), std::invalid_argument);
    CHECK_THROWS_AS((void)Rls(2, 1.2), std::invalid_argument);
    CHECK_THROWS_AS((void)Rls(2, 1.0, -1.0), std::invalid_argument);
    Rls r(2);
    const double x[3] = {1, 2, 3};
    CHECK_THROWS_AS((void)r.update(x, 1.0), std::invalid_argument);
}
