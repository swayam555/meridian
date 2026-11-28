#include "meridian/portfolio/kelly.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/portfolio/markowitz.hpp"

namespace meridian::portfolio {
namespace {

void check_binary(double p, double b) {
    if (!(p >= 0 && p <= 1 && b > 0)) throw std::invalid_argument("kelly: need 0 <= p <= 1 and b > 0");
}

}  // namespace

double kelly_binary(double p, double b) {
    check_binary(p, b);
    return std::max(0.0, (b * p - (1.0 - p)) / b);
}

double kelly_growth_binary(double p, double b, double f) {
    check_binary(p, b);
    double g = 0.0;
    if (p > 0) g += 1.0 + b * f > 0 ? p * std::log1p(b * f) : -std::numeric_limits<double>::infinity();
    if (p < 1) g += 1.0 - f > 0 ? (1.0 - p) * std::log1p(-f) : -std::numeric_limits<double>::infinity();
    return g;
}

double kelly_gaussian(double mu_excess, double sigma) {
    if (!(sigma > 0)) throw std::invalid_argument("kelly_gaussian: sigma must be positive");
    return mu_excess / (sigma * sigma);
}

double kelly_growth_gaussian(double mu_excess, double sigma, double f) {
    return f * mu_excess - 0.5 * f * f * sigma * sigma;
}

Solution kelly_multi(const numerics::Vec& mu_excess, const numerics::Mat& cov, double fraction, const Constraints& c) {
    if (!(fraction > 0)) throw std::invalid_argument("kelly_multi: fraction must be positive");
    return mean_variance(mu_excess, cov, 1.0 / fraction, c);
}

}  // namespace meridian::portfolio
