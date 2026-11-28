#include <cmath>
#include <stdexcept>

#include "meridian/ml/features.hpp"

namespace meridian::ml {

Vec ffd_weights(double d, double threshold) {
    if (!(d >= 0.0 && d <= 2.0)) throw std::invalid_argument("ffd_weights: d must be in [0, 2]");
    Vec w{1.0};
    for (int k = 1; k < 100000; ++k) {
        const double nw = -w.back() * (d - k + 1) / k;
        if (threshold > 0.0 ? std::fabs(nw) < threshold : nw == 0.0) break;
        w.push_back(nw);
    }
    return w;
}

Vec ffd_weights_n(double d, int n) {
    if (!(d >= 0.0 && d <= 2.0) || n < 1) throw std::invalid_argument("ffd_weights_n: bad arguments");
    Vec w(static_cast<std::size_t>(n));
    w[0] = 1.0;
    for (int k = 1; k < n; ++k) w[static_cast<std::size_t>(k)] = -w[static_cast<std::size_t>(k - 1)] * (d - k + 1) / k;
    return w;
}

Vec ffd_apply(std::span<const double> x, const Vec& w) {
    if (w.empty()) throw std::invalid_argument("ffd_apply: empty weights");
    if (x.size() < w.size()) return {};
    const std::size_t L = w.size(), m = x.size() - L + 1;
    Vec out(m);
    for (std::size_t i = 0; i < m; ++i) {
        double s = 0.0;
        for (std::size_t k = 0; k < L; ++k) s += w[k] * x[i + L - 1 - k];
        out[i] = s;
    }
    return out;
}

}  // namespace meridian::ml
