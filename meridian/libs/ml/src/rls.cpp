#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

Rls::Rls(int dim, double lambda_forget, double delta)
    : lam_(lambda_forget), w_(static_cast<std::size_t>(dim > 0 ? dim : 0), 0.0), P_(dim > 0 ? dim : 0, dim > 0 ? dim : 0),
      k_(w_.size(), 0.0), px_(w_.size(), 0.0) {
    if (dim < 1) throw std::invalid_argument("Rls: dim must be >= 1");
    if (!(lambda_forget > 0.0 && lambda_forget <= 1.0)) throw std::invalid_argument("Rls: forgetting must be in (0, 1]");
    if (!(delta > 0.0) || !std::isfinite(delta)) throw std::invalid_argument("Rls: delta must be positive and finite");
    for (int i = 0; i < dim; ++i) P_(i, i) = delta;
}

void Rls::update(std::span<const double> x, double y) {
    const int d = P_.rows;
    if (static_cast<int>(x.size()) != d) throw std::invalid_argument("Rls::update: size mismatch");
    const auto u = [](int i) { return static_cast<std::size_t>(i); };
    double denom = lam_, err = y;
    for (int i = 0; i < d; ++i) {
        double s = 0.0;
        for (int j = 0; j < d; ++j) s += P_(i, j) * x[u(j)];
        px_[u(i)] = s;
        denom += x[u(i)] * s;
        err -= w_[u(i)] * x[u(i)];
    }
    for (int i = 0; i < d; ++i) {
        k_[u(i)] = px_[u(i)] / denom;
        w_[u(i)] += k_[u(i)] * err;
    }
    // P <- (P - k (P x)') / lam; px = P x because P is kept symmetric. Symmetrise explicitly.
    for (int i = 0; i < d; ++i)
        for (int j = 0; j <= i; ++j) {
            const double v = (P_(i, j) - k_[u(i)] * px_[u(j)]) / lam_;
            const double v2 = (P_(j, i) - k_[u(j)] * px_[u(i)]) / lam_;
            P_(i, j) = P_(j, i) = 0.5 * (v + v2);
        }
}

}  // namespace meridian::ml
