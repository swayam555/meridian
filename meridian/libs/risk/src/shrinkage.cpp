#include "meridian/risk/shrinkage.hpp"

#include <algorithm>
#include <stdexcept>

namespace meridian::risk {
namespace {
using numerics::Mat;

Mat centred(const Mat& X, bool centre) {
    Mat Z = X;
    if (!centre) return Z;
    for (int j = 0; j < X.cols; ++j) {
        double m = 0.0;
        for (int t = 0; t < X.rows; ++t) m += X(t, j);
        m /= X.rows;
        for (int t = 0; t < X.rows; ++t) Z(t, j) -= m;
    }
    return Z;
}
}  // namespace

Mat sample_cov(const Mat& X, bool unbiased) {
    if (X.rows < 2 || X.cols < 1) throw std::invalid_argument("sample_cov: need at least 2 observations");
    const Mat Z = centred(X, true);
    Mat S = numerics::matmul(numerics::transpose(Z), Z);
    const double div = unbiased ? X.rows - 1.0 : static_cast<double>(X.rows);
    for (double& v : S.a) v /= div;
    return S;
}

ShrinkResult ledoit_wolf(const Mat& X, bool assume_centered) {
    if (X.rows < 2 || X.cols < 1) throw std::invalid_argument("ledoit_wolf: need at least 2 observations");
    const int n = X.rows, p = X.cols;
    const Mat Z = centred(X, !assume_centered);
    Mat Z2(n, p);
    for (std::size_t i = 0; i < Z.a.size(); ++i) Z2.a[i] = Z.a[i] * Z.a[i];
    Mat S = numerics::matmul(numerics::transpose(Z), Z);
    for (double& v : S.a) v /= n;
    double mu = 0.0;
    for (int i = 0; i < p; ++i) mu += S(i, i);
    mu /= p;
    // sklearn.covariance.ledoit_wolf_shrinkage, term by term.
    double delta_ = 0.0;  // sum of S_ij^2 (S already carries the 1/n)
    for (const double v : S.a) delta_ += v * v;
    const Mat G = numerics::matmul(numerics::transpose(Z2), Z2);
    double beta_ = 0.0;
    for (const double v : G.a) beta_ += v;
    double beta = (beta_ / n - delta_) / (static_cast<double>(p) * n);
    double delta = (delta_ - 2.0 * mu * (mu * p) + p * mu * mu) / p;  // sum trace(S) = mu p
    beta = std::min(beta, delta);
    const double shrink = (beta <= 0.0 || delta <= 0.0) ? 0.0 : beta / delta;
    ShrinkResult out{S, shrink};
    for (double& v : out.cov.a) v *= (1.0 - shrink);
    for (int i = 0; i < p; ++i) out.cov(i, i) += shrink * mu;
    return out;
}

}  // namespace meridian::risk
