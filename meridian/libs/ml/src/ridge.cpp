#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

Vec LinearModel::predict(const Mat& X) const {
    if (X.cols != static_cast<int>(w.size())) throw std::invalid_argument("LinearModel::predict: column mismatch");
    Vec out(static_cast<std::size_t>(X.rows));
    for (int i = 0; i < X.rows; ++i) {
        double s = b;
        for (int j = 0; j < X.cols; ++j) s += X(i, j) * w[static_cast<std::size_t>(j)];
        out[static_cast<std::size_t>(i)] = s;
    }
    return out;
}

LinearModel ridge(const Mat& X, const Vec& y, double lambda) {
    const int n = X.rows, p = X.cols;
    if (n < 1 || p < 1 || static_cast<int>(y.size()) != n) throw std::invalid_argument("ridge: bad shapes");
    if (!(lambda >= 0.0) || !std::isfinite(lambda)) throw std::invalid_argument("ridge: lambda must be finite and >= 0");
    Vec xm(static_cast<std::size_t>(p), 0.0);
    double ym = 0.0;
    for (int i = 0; i < n; ++i) {
        ym += y[static_cast<std::size_t>(i)];
        for (int j = 0; j < p; ++j) xm[static_cast<std::size_t>(j)] += X(i, j);
    }
    ym /= n;
    for (double& m : xm) m /= n;
    Mat Xc(n, p);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < p; ++j) Xc(i, j) = X(i, j) - xm[static_cast<std::size_t>(j)];
    Mat A(p, p);
    Vec rhs(static_cast<std::size_t>(p), 0.0);
    for (int i = 0; i < n; ++i) {
        const double yc = y[static_cast<std::size_t>(i)] - ym;
        for (int j = 0; j < p; ++j) {
            const double xj = Xc(i, j);
            rhs[static_cast<std::size_t>(j)] += xj * yc;
            for (int k = 0; k <= j; ++k) A(j, k) += xj * Xc(i, k);
        }
    }
    for (int j = 0; j < p; ++j) A(j, j) += lambda;
    const auto L = numerics::cholesky(A);
    if (!L) throw std::invalid_argument("ridge: singular normal equations (raise lambda)");
    LinearModel m;
    m.w = numerics::cholesky_solve(*L, rhs);
    m.b = ym;
    for (int j = 0; j < p; ++j) m.b -= xm[static_cast<std::size_t>(j)] * m.w[static_cast<std::size_t>(j)];
    return m;
}

}  // namespace meridian::ml
