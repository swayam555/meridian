// Marchenko-Pastur edges [H] and eigenvalue clipping. The empirical spectrum is in test_rmt_slow.cpp.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/eigen.hpp"
#include "meridian/risk/rmt.hpp"
#include "meridian/risk/shrinkage.hpp"

using namespace meridian::risk;
using meridian::numerics::Mat;

namespace {
Mat correlation_of(const Mat& X) {
    Mat S = sample_cov(X, true);
    Mat C(S.rows, S.cols);
    for (int i = 0; i < S.rows; ++i)
        for (int j = 0; j < S.cols; ++j) C(i, j) = S(i, j) / std::sqrt(S(i, i) * S(j, j));
    return C;
}
}  // namespace

TEST_CASE("Marchenko-Pastur edges [H]") {
    const auto b = marchenko_pastur(0.5);
    CHECK(qc::test::close(b.lo, 0.085786, 1e-6));  // (1 - sqrt .5)^2
    CHECK(qc::test::close(b.hi, 2.914214, 1e-6));
    const auto b2 = marchenko_pastur(0.25, 4.0);
    CHECK(qc::test::close(b2.lo, 4.0 * 0.25, 1e-15));  // sigma2 (1 - 1/2)^2
    CHECK(qc::test::close(b2.hi, 4.0 * 2.25, 1e-15));
    const auto b1 = marchenko_pastur(1.0);
    CHECK(qc::test::close(b1.lo, 0.0, 1e-15));
    CHECK(qc::test::close(b1.hi, 4.0, 1e-15));
    CHECK_THROWS_AS((void)marchenko_pastur(0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)marchenko_pastur(1.5), std::invalid_argument);
    CHECK_THROWS_AS((void)marchenko_pastur(0.5, -1.0), std::invalid_argument);
}

TEST_CASE("clip_eigenvalues: unit diagonal, symmetric, noise eigenvalues flattened, signal kept") {
    constexpr int T = 400, p = 40;
    qc::RngStream rng(4602, 0, 10);
    Mat X(T, p);
    for (int t = 0; t < T; ++t) {
        const double f = rng.normal();  // one common factor
        for (int j = 0; j < p; ++j) X(t, j) = 0.6 * f + rng.normal();
    }
    const Mat C = correlation_of(X);
    const double q = static_cast<double>(p) / T, hi = marchenko_pastur(q).hi;
    const Mat K = clip_eigenvalues(C, q);
    for (int i = 0; i < p; ++i) {
        CHECK(qc::test::close(K(i, i), 1.0, 1e-12));
        for (int j = 0; j < i; ++j) CHECK(K(i, j) == K(j, i));
    }
    const auto ec = meridian::numerics::sym_eigen(C).values, ek = meridian::numerics::sym_eigen(K).values;
    CHECK(ec.back() > hi);                                        // the factor is above the MP edge ...
    CHECK(ek.back() > hi);                                        // ... and survives clipping
    CHECK(ek.front() > 0.0);
    int below = 0;
    for (const double l : ec) below += l <= hi ? 1 : 0;
    CHECK(below >= p - 3);
    // all noise eigenvalues of K are equal (up to the diagonal rescale, whose effect is small here)
    // Differential: before the diagonal rescale, M = c I + sum over signal eigenpairs of (lambda_k - c) v_k v_k',
    // with c the mean of the noise eigenvalues. K must be M rescaled to unit diagonal.
    const auto e = meridian::numerics::sym_eigen(C);
    double c = 0.0;
    for (int k = 0; k < below; ++k) c += e.values[static_cast<std::size_t>(k)] / below;
    Mat M(p, p);
    for (int i = 0; i < p; ++i) {
        M(i, i) = c;
        for (int j = 0; j < p; ++j)
            for (int k = below; k < p; ++k) M(i, j) += (e.values[static_cast<std::size_t>(k)] - c) * e.vectors(i, k) * e.vectors(j, k);
    }
    double tr = 0.0;
    for (int i = 0; i < p; ++i) tr += M(i, i);
    CHECK(qc::test::close(tr, static_cast<double>(p), 1e-10));  // clipping preserves the trace
    for (int i = 0; i < p; ++i)
        for (int j = 0; j < p; ++j) CHECK(qc::test::close(K(i, j), M(i, j) / std::sqrt(M(i, i) * M(j, j)), 1e-12));
    // Identity in, identity out
    CHECK(qc::test::close(clip_eigenvalues(Mat::identity(5), 0.2)(2, 2), 1.0, 1e-12));
    CHECK_THROWS_AS((void)clip_eigenvalues(Mat(2, 3), 0.2), std::invalid_argument);
}
