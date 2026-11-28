#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

void Standardizer::fit(const Mat& X) {
    if (X.rows < 1 || X.cols < 1) throw std::invalid_argument("Standardizer::fit: empty matrix");
    const auto p = static_cast<std::size_t>(X.cols);
    mean.assign(p, 0.0);
    sd.assign(p, 0.0);
    for (int i = 0; i < X.rows; ++i)
        for (int j = 0; j < X.cols; ++j) {
            const double v = X(i, j);
            if (!std::isfinite(v)) throw std::invalid_argument("Standardizer::fit: non-finite value");
            mean[static_cast<std::size_t>(j)] += v;
        }
    for (double& m : mean) m /= X.rows;
    for (int i = 0; i < X.rows; ++i)
        for (int j = 0; j < X.cols; ++j) {
            const double d = X(i, j) - mean[static_cast<std::size_t>(j)];
            sd[static_cast<std::size_t>(j)] += d * d;
        }
    for (double& s : sd) {
        s = std::sqrt(s / X.rows);
        if (!(s > 0.0)) s = 1.0;
    }
}

Mat Standardizer::transform(const Mat& X) const {
    if (X.cols != static_cast<int>(mean.size())) throw std::invalid_argument("Standardizer::transform: column mismatch");
    Mat out(X.rows, X.cols);
    for (int i = 0; i < X.rows; ++i)
        for (int j = 0; j < X.cols; ++j)
            out(i, j) = (X(i, j) - mean[static_cast<std::size_t>(j)]) / sd[static_cast<std::size_t>(j)];
    return out;
}

}  // namespace meridian::ml
