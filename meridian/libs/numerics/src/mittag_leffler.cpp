// Mittag-Leffler function E_{alpha,beta}(z) = sum_k z^k / Gamma(alpha k + beta).
#include <algorithm>
#include <cmath>
#include <limits>

#include "meridian/numerics/special.hpp"

namespace meridian::numerics {

namespace {

using Cx = std::complex<double>;

Cx series(double alpha, double beta, Cx z) {
    Cx zk(1.0, 0.0), sum = rgamma_(beta) * zk;
    double max_term = std::abs(sum);
    for (int k = 1; k < 5000; ++k) {
        zk *= z;
        const Cx term = zk * rgamma_(alpha * k + beta);
        sum += term;
        max_term = std::max(max_term, std::abs(term));
        if (std::abs(term) <= 1e-20 * max_term && k > 2 && alpha * k + beta > 1.0) break;
    }
    return sum;
}

// Real z < 0, 0 < alpha <= 1: E = [alpha == 1] z^{1-beta} e^z - sum_{k>=1} z^{-k} / Gamma(beta - alpha k)
// (Gorenflo-Mainardi; for alpha < 1 the exponential contribution is beyond all orders on the negative axis).
double asymptotic_negative(double alpha, double beta, double z) {
    double sum = 0.0, prev = std::numeric_limits<double>::infinity();
    double zk = 1.0;
    for (int k = 1; k <= 80; ++k) {
        zk /= z;
        const double term = zk * rgamma_(beta - alpha * k);
        if (std::fabs(term) > prev && k > 3) break;  // smallest term reached: the asymptotic series starts to diverge
        if (term != 0.0) prev = std::fabs(term);
        sum -= term;
        if (std::fabs(term) < 1e-18 * std::fabs(sum) && term != 0.0) break;
    }
    if (alpha == 1.0) sum += std::pow(Cx(z, 0.0), Cx(1.0 - beta, 0.0)).real() * std::exp(z);
    return sum;
}

}  // namespace

Cx mittag_leffler(double alpha, double beta, Cx z) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if (!(alpha > 0) || !(beta > 0) || std::isnan(z.real()) || std::isnan(z.imag())) return {nan, nan};
    if (std::abs(z) <= 5.0) return series(alpha, beta, z);
    if (z.imag() == 0.0 && z.real() < 0.0 && alpha <= 1.0) return {asymptotic_negative(alpha, beta, z.real()), 0.0};
    return {nan, nan};
}

}  // namespace meridian::numerics
