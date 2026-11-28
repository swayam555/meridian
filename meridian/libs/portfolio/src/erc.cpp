#include <cmath>
#include <stdexcept>

#include "meridian/portfolio/constraints.hpp"
#include "meridian/portfolio/risk_parity.hpp"

namespace meridian::portfolio {

using numerics::Mat;
using numerics::Vec;

Vec erc(const Mat& cov, double tol, int max_iter) {
    detail::check_cov(cov, "erc");
    const int n = cov.rows;
    const auto N = static_cast<std::size_t>(n);
    for (int i = 0; i < n; ++i) {
        if (!(cov(i, i) > 0)) throw std::invalid_argument("erc: variances must be positive");
    }
    const double budget = 1.0 / n;
    Vec x(N);
    for (int i = 0; i < n; ++i) x[static_cast<std::size_t>(i)] = 1.0 / std::sqrt(cov(i, i));
    // At the solution x'Sx = sum of budgets = 1.
    const double q0 = numerics::dot(x, numerics::matvec(cov, x));
    if (q0 > 0)
        for (double& v : x) v /= std::sqrt(q0);

    for (int it = 0; it < max_iter; ++it) {
        for (int i = 0; i < n; ++i) {
            double c = 0.0;
            for (int j = 0; j < n; ++j) {
                if (j != i) c += cov(i, j) * x[static_cast<std::size_t>(j)];
            }
            const double a = cov(i, i), root = std::sqrt(c * c + 4.0 * a * budget);
            // Positive root of a x^2 + c x - budget = 0, written to avoid cancellation.
            x[static_cast<std::size_t>(i)] = c > 0 ? 2.0 * budget / (c + root) : (root - c) / (2.0 * a);
        }
        const Vec sx = numerics::matvec(cov, x);
        double worst = 0.0;
        for (std::size_t i = 0; i < N; ++i) worst = std::fmax(worst, std::fabs(x[i] * sx[i] - budget) / budget);
        if (!std::isfinite(worst)) break;
        if (worst < tol) {
            double sum = 0.0;
            for (const double v : x) sum += v;
            for (double& v : x) v /= sum;
            return x;
        }
    }
    return {};
}

}  // namespace meridian::portfolio
