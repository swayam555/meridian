// Raw SVI: total variance, derivatives, Durrleman g, domain check.
#include <cmath>

#include "meridian/pricing/svi.hpp"

namespace meridian::pricing {

double svi_w(const SviRaw& p, double k) {
    const double x = k - p.m;
    return p.a + p.b * (p.rho * x + std::sqrt(x * x + p.sigma * p.sigma));
}
double svi_dw(const SviRaw& p, double k) {
    const double x = k - p.m;
    return p.b * (p.rho + x / std::sqrt(x * x + p.sigma * p.sigma));
}
double svi_d2w(const SviRaw& p, double k) {
    const double x = k - p.m;
    const double r2 = x * x + p.sigma * p.sigma;
    return p.b * p.sigma * p.sigma / (r2 * std::sqrt(r2));
}

double durrleman_g(double k, double w, double w1, double w2) {
    if (!(w > 0.0)) return std::nan("");
    const double t = 1.0 - 0.5 * k * w1 / w;
    return t * t - 0.25 * w1 * w1 * (1.0 / w + 0.25) + 0.5 * w2;
}

double svi_g(const SviRaw& p, double k) { return durrleman_g(k, svi_w(p, k), svi_dw(p, k), svi_d2w(p, k)); }

bool svi_valid(const SviRaw& p) {
    return p.b >= 0.0 && std::fabs(p.rho) < 1.0 && p.sigma > 0.0 &&
           p.a + p.b * p.sigma * std::sqrt(1.0 - p.rho * p.rho) >= 0.0;
}

}  // namespace meridian::pricing
