// Covariance estimation: sample covariance and Ledoit-Wolf (2004) shrinkage toward mu*I, sklearn LedoitWolf convention.
#pragma once
#include "meridian/numerics/linalg.hpp"

namespace meridian::risk {

struct ShrinkResult {
    numerics::Mat cov;
    double delta;
};

// X is T x p (rows are observations). Columns are centred by their means; divisor T-1 if unbiased else T.
// Throws std::invalid_argument if T < 2.
[[nodiscard]] numerics::Mat sample_cov(const numerics::Mat& X, bool unbiased);
// sklearn.covariance.LedoitWolf(assume_centered).fit(X): S = X'X/T (biased, after centring unless assume_centered),
// mu = tr(S)/p, cov = (1-delta) S + delta mu I with delta = min(beta, d2)/d2 (LW 2004 eq. 14 normalised by p).
[[nodiscard]] ShrinkResult ledoit_wolf(const numerics::Mat& X, bool assume_centered = false);

}  // namespace meridian::risk
