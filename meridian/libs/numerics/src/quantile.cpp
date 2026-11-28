#include "meridian/numerics/quantile.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::numerics {

double quantile_type7(std::vector<double> x, double p) {
    if (x.empty()) throw std::invalid_argument("quantile_type7: empty sample");
    if (!(p >= 0.0 && p <= 1.0)) throw std::invalid_argument("quantile_type7: p must be in [0, 1]");
    for (double v : x) {
        if (std::isnan(v)) throw std::invalid_argument("quantile_type7: NaN in sample");
    }
    std::sort(x.begin(), x.end());
    const double h = static_cast<double>(x.size() - 1) * p;
    const double fl = std::floor(h);
    const std::size_t lo = static_cast<std::size_t>(fl);
    const std::size_t hi = std::min(lo + 1, x.size() - 1);
    const double t = h - fl, a = x[lo], b = x[hi];
    if (t == 0.0) return a;
    return t < 0.5 ? a + (b - a) * t : b - (b - a) * (1.0 - t);  // NumPy's monotone lerp
}

}  // namespace meridian::numerics
