// Shared inputs for the portfolio tests. Reference literals in the tests come from numpy 2.5.5 / scipy 1.18.1 on the
// five-asset market below (script run once outside the build; method stated next to each literal).
#pragma once
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/numerics/linalg.hpp"

namespace pt {

using meridian::numerics::Mat;
using meridian::numerics::Vec;

// Random SPD covariance: correlated factors times per-asset volatilities in [0.08, 0.35].
inline Mat random_cov(qc::RngStream& rng, int n) {
    const int k = 2 * n + 5;
    Mat A(n, k);
    for (double& v : A.a) v = rng.normal();
    Mat S = meridian::numerics::matmul(A, meridian::numerics::transpose(A));
    Vec vol(static_cast<std::size_t>(n));
    for (double& v : vol) v = 0.08 + 0.27 * rng.uniform();
    Mat C(n, n);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            C(i, j) = S(i, j) / std::sqrt(S(i, i) * S(j, j)) * vol[static_cast<std::size_t>(i)] *
                      vol[static_cast<std::size_t>(j)];
    return C;
}

inline Vec random_mu(qc::RngStream& rng, int n) {
    Vec mu(static_cast<std::size_t>(n));
    for (double& v : mu) v = 0.01 + 0.12 * rng.uniform();
    return mu;
}

inline Mat market_cov() {
    const double vol[5] = {0.10, 0.15, 0.20, 0.25, 0.30};
    const double C[5][5] = {{1, .6, .3, .1, 0},
                            {.6, 1, .2, .15, .05},
                            {.3, .2, 1, .5, .4},
                            {.1, .15, .5, 1, .35},
                            {0, .05, .4, .35, 1}};
    Mat S(5, 5);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) S(i, j) = C[i][j] * vol[i] * vol[j];
    return S;
}
inline Vec market_mu() { return {0.05, 0.04, 0.09, 0.07, 0.12}; }

inline double sum(const Vec& v) {
    double s = 0.0;
    for (const double x : v) s += x;
    return s;
}

inline void check_vec(const Vec& got, const Vec& want, double tol) {
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) {
        INFO("index ", i, " got ", got[i], " want ", want[i]);
        CHECK(std::fabs(got[i] - want[i]) <= tol);
    }
}

}  // namespace pt
