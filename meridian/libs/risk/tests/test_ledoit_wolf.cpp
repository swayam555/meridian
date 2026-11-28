// Ledoit-Wolf (sklearn LedoitWolf convention): vectorised vs naive implementation, properties.
// NOTE: scikit-learn is not installed on this machine, so no sklearn literals are pasted in. Agreement with sklearn is
// therefore NOT claimed: the check below is vectorised-vs-naive on the published LW 2004 formula, nothing more.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/linalg.hpp"
#include "meridian/risk/shrinkage.hpp"

using namespace meridian::risk;
using meridian::numerics::Mat;

namespace {
Mat randn(std::uint64_t seed, int T, int p, double scale = 1.0) {
    qc::RngStream rng(seed, 0, 10);
    Mat X(T, p);
    for (int t = 0; t < T; ++t) {
        const double common = rng.normal();
        for (int j = 0; j < p; ++j) X(t, j) = scale * (0.5 * common + (1.0 + 0.1 * j) * rng.normal());
    }
    return X;
}

// LW 2004 with explicit loops: S = (1/n) sum x x', m = tr(S)/p, d2 = |S - mI|^2/p,
// bbar2 = (1/n^2) sum_k |x_k x_k' - S|^2 / p, b2 = min(bbar2, d2), delta = b2/d2.
ShrinkResult naive_lw(const Mat& X, bool assume_centered) {
    const int n = X.rows, p = X.cols;
    std::vector<double> mean(static_cast<std::size_t>(p), 0.0);
    if (!assume_centered) {
        for (int k = 0; k < n; ++k)
            for (int j = 0; j < p; ++j) mean[static_cast<std::size_t>(j)] += X(k, j) / n;
    }
    Mat S(p, p);
    for (int k = 0; k < n; ++k)
        for (int i = 0; i < p; ++i)
            for (int j = 0; j < p; ++j) S(i, j) += (X(k, i) - mean[static_cast<std::size_t>(i)]) * (X(k, j) - mean[static_cast<std::size_t>(j)]) / n;
    double m = 0.0;
    for (int i = 0; i < p; ++i) m += S(i, i) / p;
    double d2 = 0.0;
    for (int i = 0; i < p; ++i)
        for (int j = 0; j < p; ++j) d2 += (S(i, j) - (i == j ? m : 0.0)) * (S(i, j) - (i == j ? m : 0.0));
    d2 /= p;
    double bbar2 = 0.0;
    for (int k = 0; k < n; ++k)
        for (int i = 0; i < p; ++i)
            for (int j = 0; j < p; ++j) {
                const double xx = (X(k, i) - mean[static_cast<std::size_t>(i)]) * (X(k, j) - mean[static_cast<std::size_t>(j)]);
                bbar2 += (xx - S(i, j)) * (xx - S(i, j));
            }
    bbar2 /= (static_cast<double>(n) * n * p);
    const double delta = std::min(bbar2, d2) / d2;
    ShrinkResult r{Mat(p, p), delta};
    for (int i = 0; i < p; ++i)
        for (int j = 0; j < p; ++j) r.cov(i, j) = (1.0 - delta) * S(i, j) + (i == j ? delta * m : 0.0);
    return r;
}
}  // namespace

TEST_CASE("Ledoit-Wolf: vectorised equals naive loops on a 20 x 5 Philox matrix [H]") {
    Mat X = randn(4501, 20, 5);
    for (int t = 0; t < X.rows; ++t)
        for (int j = 0; j < X.cols; ++j) X(t, j) *= 1.0 + j;  // spread the variances so that 0 < delta < 1
    const auto a = ledoit_wolf(X), b = naive_lw(X, false);
    CHECK(qc::test::close(a.delta, b.delta, 1e-12));
    for (std::size_t i = 0; i < a.cov.a.size(); ++i) CHECK(qc::test::close(a.cov.a[i], b.cov.a[i], 1e-12));
    MESSAGE("delta = " << a.delta);
    CHECK(a.delta > 0.0);
    CHECK(a.delta < 1.0);
    for (const std::uint64_t seed : {4502u, 4503u, 4504u}) {  // a few more shapes, including p > T
        for (const auto& shape : {std::pair{40, 8}, std::pair{15, 15}, std::pair{10, 25}}) {
            const Mat Y = randn(seed, shape.first, shape.second, 0.01);
            const auto u = ledoit_wolf(Y), v = naive_lw(Y, false);
            CHECK(qc::test::close(u.delta, v.delta, 1e-10));
            for (std::size_t i = 0; i < u.cov.a.size(); ++i) CHECK(qc::test::close(u.cov.a[i], v.cov.a[i], 1e-14, 1e-10));
        }
    }
    const auto c = ledoit_wolf(X, true), d = naive_lw(X, true);  // assume_centered: no mean removal
    CHECK(qc::test::close(c.delta, d.delta, 1e-12));
    for (std::size_t i = 0; i < c.cov.a.size(); ++i) CHECK(qc::test::close(c.cov.a[i], d.cov.a[i], 1e-12));
}

TEST_CASE("Ledoit-Wolf properties [H]: delta in [0,1], SPD, trace preserved, shrinks toward mu I") {
    for (const auto& shape : {std::pair{20, 5}, std::pair{10, 25}, std::pair{500, 12}}) {
        const Mat X = randn(4510, shape.first, shape.second);
        const auto r = ledoit_wolf(X);
        CHECK(r.delta >= 0.0);
        CHECK(r.delta <= 1.0);
        CHECK(meridian::numerics::cholesky(r.cov).has_value());  // SPD even when p > T
        const Mat S = sample_cov(X, false);
        double trs = 0.0, trl = 0.0;
        for (int i = 0; i < S.rows; ++i) {
            trs += S(i, i);
            trl += r.cov(i, i);
        }
        CHECK(qc::test::close(trs, trl, 1e-12, 1e-12));
        for (int i = 0; i < S.rows; ++i)  // off-diagonals scale by exactly (1 - delta)
            for (int j = 0; j < i; ++j) CHECK(qc::test::close(r.cov(i, j), (1.0 - r.delta) * S(i, j), 1e-14, 1e-12));
    }
}

TEST_CASE("Ledoit-Wolf: T >> p gives delta < 0.01 (T = 1e5, p = 5)") {
    // delta -> 0 needs a true covariance that is NOT a multiple of I (see the next case); randn has unequal variances.
    const Mat X = randn(4520, 100000, 5);
    const auto r = ledoit_wolf(X);
    CHECK(r.delta < 0.01);
    MESSAGE("delta = " << r.delta);
}

TEST_CASE("Ledoit-Wolf: when the truth IS mu I the intensity stays large however long the sample") {
    qc::RngStream rng(4521, 0, 10);
    Mat X(20000, 5);
    for (double& v : X.a) v = rng.normal();
    CHECK(ledoit_wolf(X).delta > 0.2);
}

TEST_CASE("sample_cov: biased and unbiased divisors; input validation") {
    const Mat X = randn(4530, 12, 3);
    const Mat b = sample_cov(X, false), u = sample_cov(X, true);
    for (std::size_t i = 0; i < b.a.size(); ++i) CHECK(qc::test::close(u.a[i], b.a[i] * 12.0 / 11.0, 1e-14, 1e-13));
    Mat Y(3, 1);
    Y(0, 0) = 1.0;
    Y(1, 0) = 2.0;
    Y(2, 0) = 4.0;
    CHECK(qc::test::close(sample_cov(Y, true)(0, 0), 2.3333333333333335, 1e-14));  // variance of {1, 2, 4}
    CHECK_THROWS_AS((void)sample_cov(Mat(1, 3), true), std::invalid_argument);
    CHECK_THROWS_AS((void)ledoit_wolf(Mat(1, 3)), std::invalid_argument);
}
