// GLFT closed form (Gueant 2017 approximation) and the constants shared with the exact solution.
#include <cmath>
#include <stdexcept>
#include <string>

#include "meridian/mm/glft.hpp"

namespace meridian::mm {
namespace {
void check(const GlftParams& p, const char* who) {
    if (!(p.gamma > 0.0) || !(p.k > 0.0) || !(p.A > 0.0) || !(p.sigma >= 0.0) || !std::isfinite(p.gamma) ||
        !std::isfinite(p.k) || !std::isfinite(p.A) || !std::isfinite(p.sigma) || p.Q < 1)
        throw std::invalid_argument(std::string(who) + ": need finite gamma, k, A > 0, sigma >= 0 and Q >= 1");
}
}  // namespace

double glft_c1(const GlftParams& p) {
    check(p, "glft_c1");
    return std::log1p(p.gamma / p.k) / p.gamma;
}

double glft_c2(const GlftParams& p) {
    check(p, "glft_c2");
    // (1 + gamma/k)^(k/gamma + 1) as exp(): finite for every gamma > 0 in range of a double.
    const double growth = std::exp((p.k / p.gamma + 1.0) * std::log1p(p.gamma / p.k));
    return std::sqrt(p.gamma / (2.0 * p.A * p.k) * growth) * p.sigma;
}

double glft_alpha(const GlftParams& p) {
    check(p, "glft_alpha");
    return 0.5 * p.k * p.gamma * p.sigma * p.sigma;
}

double glft_eta(const GlftParams& p) {
    check(p, "glft_eta");
    return p.A * std::exp(-(1.0 + p.k / p.gamma) * std::log1p(p.gamma / p.k));
}

Quotes glft_closed_form(double q, const GlftParams& p) {
    const double c1 = glft_c1(p), c2 = glft_c2(p);
    Quotes out{c1 + 0.5 * (2.0 * q + 1.0) * c2, c1 - 0.5 * (2.0 * q - 1.0) * c2};
    if (q >= p.Q) out.bid_off = kNoQuote;
    if (q <= -p.Q) out.ask_off = kNoQuote;
    return out;
}

}  // namespace meridian::mm
