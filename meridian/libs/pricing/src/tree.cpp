#include "meridian/pricing/tree.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace meridian::pricing {

double crr_price(double S, double K, double T, double r, double q, double sigma, int steps, bool call, bool american) {
    if (!(S > 0.0) || !(K > 0.0) || !(T > 0.0) || !(sigma > 0.0) || steps < 1) {
        throw std::invalid_argument("crr_price: need S, K, T, sigma > 0 and steps >= 1");
    }
    const double dt = T / steps, u = std::exp(sigma * std::sqrt(dt)), d = 1.0 / u;
    const double p = (std::exp((r - q) * dt) - d) / (u - d);
    if (!(p >= 0.0 && p <= 1.0)) throw std::invalid_argument("crr_price: no-arbitrage violated; increase steps");
    const double disc = std::exp(-r * dt), pu = disc * p, pd = disc * (1.0 - p);
    const double sgn = call ? 1.0 : -1.0;
    const double ud = u / d;  // node (n, j): S u^j d^{n-j} = S d^n (u/d)^j
    std::vector<double> v(static_cast<std::size_t>(steps) + 1);
    double base = S * std::pow(d, steps);
    double sj = base;
    for (int j = 0; j <= steps; ++j, sj *= ud) v[static_cast<std::size_t>(j)] = std::max(sgn * (sj - K), 0.0);
    for (int n = steps - 1; n >= 0; --n) {
        base = S * std::pow(d, n);
        sj = base;
        for (int j = 0; j <= n; ++j, sj *= ud) {
            const std::size_t jj = static_cast<std::size_t>(j);
            double val = pu * v[jj + 1] + pd * v[jj];
            if (american) val = std::max(val, sgn * (sj - K));
            v[jj] = val;
        }
    }
    return v[0];
}

}  // namespace meridian::pricing
