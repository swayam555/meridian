// Empirical Marchenko-Pastur spectrum (stat). Slow: Jacobi on a 1000 x 1000 matrix takes about a minute.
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

TEST_CASE("white-noise correlation: 99% of eigenvalues lie in [0.08, 2.95], T=2000 p=1000 (stat)") {
    constexpr int T = 2000, p = 1000;
    qc::RngStream rng(4601, 0, 10);
    Mat X(T, p);
    for (double& v : X.a) v = rng.normal();
    const auto ev = meridian::numerics::sym_eigen(correlation_of(X)).values;
    int inside = 0;
    for (const double l : ev) inside += (l >= 0.08 && l <= 2.95) ? 1 : 0;
    CHECK(inside >= 990);
    MESSAGE("inside = " << inside << " of " << p << ", min " << ev.front() << ", max " << ev.back());
}
