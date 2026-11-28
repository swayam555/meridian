#include "meridian/pricing/lewis.hpp"

#include "meridian/numerics/quadrature.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace meridian::pricing {
namespace {
using cd = std::complex<double>;
constexpr int kNodes = 32;
}  // namespace

double lewis_price(const LogCf& cf, double S, double K, double r, double q, bool call, double tol) {
    if (!(S > 0.0) || !(K > 0.0) || !(tol > 0.0)) throw std::invalid_argument("lewis_price: S, K, tol must be positive");
    static const numerics::GaussRule gl = numerics::gauss_legendre(kNodes);
    const double T = cf.T(), mu = (r - q) * T;
    const double F = S * std::exp(mu), k = std::log(F / K);
    const cd shift(0.0, -0.5);
    auto g = [&](double u) {
        const cd z = cd(u, 0.0) + shift;
        const cd phic = cf.phi(z) * std::exp(-cd(0.0, 1.0) * z * mu);
        return (std::exp(cd(0.0, u * k)) * phic).real() / (u * u + 0.25);
    };
    constexpr double h = 1.0;
    constexpr int kMaxPanels = 4000;
    double total = 0.0;
    int small_run = 0;
    for (int p = 0; p < kMaxPanels && small_run < 3; ++p) {
        double panel = 0.0;
        for (int i = 0; i < kNodes; ++i) {
            const double u = (p + 0.5 * (gl.x[static_cast<std::size_t>(i)] + 1.0)) * h;
            panel += gl.w[static_cast<std::size_t>(i)] * g(u);
        }
        panel *= 0.5 * h;
        total += panel;
        small_run = std::fabs(panel) < 0.01 * tol ? small_run + 1 : 0;
    }
    const double dr = std::exp(-r * T);
    const double c = dr * (F - std::sqrt(F * K) / std::numbers::pi * total);
    return call ? c : c - S * std::exp(-q * T) + K * dr;
}

}  // namespace meridian::pricing
