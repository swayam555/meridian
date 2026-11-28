// Elastic net by cyclic coordinate descent: ridge limit, KKT, lambda_max.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>

#include "meridian/ml/linear.hpp"

using namespace meridian::ml;

namespace {
struct Data { Mat X; Vec y; };
Data make(int n, int p, std::uint64_t seed) {
    qc::RngStream rng(seed, 0, 10);
    Data d{Mat(n, p), Vec(static_cast<std::size_t>(n))};
    for (int i = 0; i < n; ++i) {
        const double common = rng.normal();
        for (int j = 0; j < p; ++j) d.X(i, j) = 0.6 * common + rng.normal() + 2.0 * j;  // correlated, offset, unequal means
        d.y[static_cast<std::size_t>(i)] = 3.0 + 2.0 * d.X(i, 0) - 1.5 * d.X(i, 2) + 0.8 * rng.normal();
    }
    return d;
}
// Independent KKT residual of (1/2n)||y - b - Xw||^2 + lam (a|w|_1 + (1-a)/2|w|^2), using the model's own intercept.
double kkt(const Data& d, const LinearModel& m, double lam, double a) {
    const int n = d.X.rows, p = d.X.cols;
    double worst = 0;
    for (int j = 0; j < p; ++j) {
        double g = lam * (1 - a) * m.w[static_cast<std::size_t>(j)];
        for (int i = 0; i < n; ++i) {
            double r = d.y[static_cast<std::size_t>(i)] - m.b;
            for (int k = 0; k < p; ++k) r -= d.X(i, k) * m.w[static_cast<std::size_t>(k)];
            g -= d.X(i, j) * r / n;
        }
        const double wj = m.w[static_cast<std::size_t>(j)];
        const double v = wj != 0 ? std::fabs(g + lam * a * (wj > 0 ? 1 : -1)) : std::fmax(std::fabs(g) - lam * a, 0.0);
        worst = std::fmax(worst, v);
    }
    return worst;
}
}  // namespace

TEST_CASE("l1_ratio = 0 equals ridge with lambda_ridge = n * lambda_en") {
    const Data d = make(300, 6, 21);
    const double lam = 0.05;
    const LassoResult r = elastic_net(d.X, d.y, lam, 0.0, 1e-12);
    const LinearModel ref = ridge(d.X, d.y, 300 * lam);
    // abs 1e-8: CD stops at KKT <= 1e-12, and the problem has curvature >= lam, so w error <= 1e-12 / lam.
    for (int j = 0; j < 6; ++j) CHECK(qc::test::close(r.m.w[static_cast<std::size_t>(j)], ref.w[static_cast<std::size_t>(j)], 1e-8));
    CHECK(qc::test::close(r.m.b, ref.b, 1e-7));
}

TEST_CASE("KKT conditions hold at the solution (lasso and elastic net)") {
    const Data d = make(300, 8, 22);
    for (const double a : {1.0, 0.5, 0.1}) {
        for (const double lam : {0.5, 0.1, 0.01}) {
            const LassoResult r = elastic_net(d.X, d.y, lam, a);
            CHECK(r.kkt_violation < 1e-8);
            CHECK(kkt(d, r.m, lam, a) < 1e-8);   // independent re-computation
        }
    }
    const LassoResult sparse = elastic_net(d.X, d.y, 0.8, 1.0);
    const auto zeros = std::count(sparse.m.w.begin(), sparse.m.w.end(), 0.0);
    CHECK(zeros >= 3);                    // a strong penalty must zero out the pure-noise columns
    CHECK(sparse.m.w[0] != 0.0);
}

TEST_CASE("lambda >= lambda_max gives the exact zero solution") {
    const Data d = make(200, 5, 23);
    double ym = 0;
    for (double v : d.y) ym += v / 200;
    double lmax = 0;
    for (int j = 0; j < 5; ++j) {
        double xm = 0, s = 0;
        for (int i = 0; i < 200; ++i) xm += d.X(i, j) / 200;
        for (int i = 0; i < 200; ++i) s += (d.X(i, j) - xm) * (d.y[static_cast<std::size_t>(i)] - ym);
        lmax = std::fmax(lmax, std::fabs(s) / 200);
    }
    for (const double lam : {lmax, 1.0001 * lmax, 10 * lmax}) {
        const LassoResult r = elastic_net(d.X, d.y, lam, 1.0);
        for (const double w : r.m.w) CHECK(w == 0.0);
        CHECK(qc::test::close(r.m.b, ym, 1e-12));
    }
    const LassoResult below = elastic_net(d.X, d.y, 0.9 * lmax, 1.0);
    CHECK(std::any_of(below.m.w.begin(), below.m.w.end(), [](double w) { return w != 0.0; }));
}

TEST_CASE("elastic net is deterministic and validates input") {
    const Data d = make(100, 4, 24);
    const LassoResult a = elastic_net(d.X, d.y, 0.1, 0.7), b = elastic_net(d.X, d.y, 0.1, 0.7);
    CHECK(a.iters == b.iters);
    for (int j = 0; j < 4; ++j) CHECK(a.m.w[static_cast<std::size_t>(j)] == b.m.w[static_cast<std::size_t>(j)]);
    CHECK_THROWS_AS((void)elastic_net(d.X, d.y, 0.1, 1.5), std::invalid_argument);
    CHECK_THROWS_AS((void)elastic_net(d.X, d.y, -0.1, 0.5), std::invalid_argument);
    Mat one(100, 1);   // constant column: weight stays 0, no division by zero
    const LassoResult c = elastic_net(one, d.y, 0.1, 0.5);
    CHECK(c.m.w[0] == 0.0);
}
