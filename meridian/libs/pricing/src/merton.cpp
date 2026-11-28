#include "meridian/pricing/merton.hpp"

#include <cmath>
#include <stdexcept>

#include "meridian/pricing/black_scholes.hpp"

namespace meridian::pricing {

double merton_series(double S, double K, double T, double r, double q, double sigma, double lambda, double mu_j,
                     double sigma_j, bool call, int terms) {
    if (!(T > 0.0) || terms < 1 || !(lambda >= 0.0)) throw std::invalid_argument("merton_series: bad inputs");
    const double kbar = std::exp(mu_j + 0.5 * sigma_j * sigma_j) - 1.0;
    const double lp = lambda * (1.0 + kbar) * T;
    double sum = 0.0, log_fact = 0.0;
    const double log_lp = lp > 0.0 ? std::log(lp) : 0.0;
    for (int n = 0; n < terms; ++n) {
        if (n > 0) log_fact += std::log(static_cast<double>(n));
        if (lp <= 0.0 && n > 0) break;  // lambda = 0: only the no-jump term has weight
        const double w = std::exp(-lp + n * log_lp - log_fact);
        if (w == 0.0 && n > lp) break;  // remaining Poisson weights underflow
        const double sn = std::sqrt(sigma * sigma + n * sigma_j * sigma_j / T);
        const double rn = r - lambda * kbar + n * std::log1p(kbar) / T;
        sum += w * bs_price(S, K, T, rn, q, sn, call);
    }
    return sum;
}

}  // namespace meridian::pricing
