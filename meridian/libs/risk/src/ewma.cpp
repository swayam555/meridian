#include <stdexcept>

#include "meridian/risk/garch.hpp"

namespace meridian::risk {

std::vector<double> ewma_var(std::span<const double> r, double lambda, double init_var) {
    if (!(lambda >= 0.0 && lambda <= 1.0) || !(init_var >= 0.0)) {
        throw std::invalid_argument("ewma_var: need 0 <= lambda <= 1 and init_var >= 0");
    }
    std::vector<double> v(r.size());
    if (r.empty()) return v;
    v[0] = init_var;
    for (std::size_t t = 1; t < r.size(); ++t) v[t] = lambda * v[t - 1] + (1.0 - lambda) * r[t - 1] * r[t - 1];
    return v;
}

}  // namespace meridian::risk
