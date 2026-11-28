// Bertram (2010) optimal symmetric bands for an OU spread with a round-trip cost. The renewal time is
// E[T] = (pi/theta)(erfi((hi-mu) sqrt(theta)/sigma) - erfi((lo-mu) sqrt(theta)/sigma)) and the objective is the return
// per unit time (hi - lo - c) / E[T] (formulas from a secondary source; the tests check them against independent
// quadrature of the hitting-time integral, not against the paper's numbers).
#include <cmath>
#include <numbers>
#include <stdexcept>

#include "meridian/alpha/ou.hpp"
#include "meridian/numerics/optim.hpp"
#include "meridian/numerics/special.hpp"

namespace meridian::alpha {
namespace {
void need_fit(const OuFit& f) {
    if (!f.ok || !(f.theta > 0.0) || !(f.sigma > 0.0)) throw std::invalid_argument("bertram: the OU fit is not usable");
}
}  // namespace

double bertram_cycle_time(const OuFit& f, double lo, double hi) {
    need_fit(f);
    if (!(hi > lo)) throw std::invalid_argument("bertram_cycle_time: needs lo < hi");
    const double k = std::sqrt(f.theta) / f.sigma;
    return std::numbers::pi / f.theta * (numerics::erfi((hi - f.mu) * k) - numerics::erfi((lo - f.mu) * k));
}

double bertram_return_rate(const OuFit& f, double lo, double hi, double cost) {
    return (hi - lo - cost) / bertram_cycle_time(f, lo, hi);
}

BertramBands bertram_optimal(const OuFit& f, double cost) {
    need_fit(f);
    if (!(cost > 0.0)) throw std::invalid_argument("bertram_optimal: cost must be positive");
    const double k = std::sqrt(f.theta) / f.sigma;
    const double ct = cost * k;  // cost in units of sigma / sqrt(theta)
    if (ct > 40.0) throw std::invalid_argument("bertram_optimal: cost too large for erfi (c sqrt(theta)/sigma > 40)");
    // g(u) = (2u - ct) / erfi(u) on u > ct / 2, u = d sqrt(theta)/sigma; R = sigma sqrt(theta) g / (2 pi).
    const auto g = [&](double u) { return (2.0 * u - ct) / numerics::erfi(u); };
    const double lo = 0.5 * ct, hi = std::min(25.0, lo + 8.0);
    const auto best = numerics::brent_min([&](double u) { return -g(u); }, lo + 1e-12, hi, 1e-12);
    const double d = best.x / k;
    BertramBands b;
    b.entry = f.mu + d, b.exit = f.mu - d;
    b.expected_cycle_time = bertram_cycle_time(f, b.exit, b.entry);
    b.expected_return_per_time = (2.0 * d - cost) / b.expected_cycle_time;
    return b;
}

}  // namespace meridian::alpha
