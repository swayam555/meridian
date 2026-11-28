#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "meridian/numerics/quantile.hpp"
#include "meridian/numerics/special.hpp"
#include "meridian/risk/var.hpp"

namespace meridian::risk {
namespace {
void check_c(double c) {
    if (!(c > 0.0 && c < 1.0)) throw std::invalid_argument("risk: confidence level must be in (0, 1)");
}
double phi(double z) { return std::exp(-0.5 * z * z) / std::sqrt(2.0 * std::numbers::pi); }
}  // namespace

VarEs historical(std::span<const double> pnl, double c) {
    check_c(c);
    if (pnl.empty()) throw std::invalid_argument("historical: empty sample");
    std::vector<double> loss(pnl.size());
    for (std::size_t i = 0; i < pnl.size(); ++i) loss[i] = -pnl[i];
    const double v = numerics::quantile_type7(loss, c);  // throws on NaN
    double sum = 0.0;
    std::size_t k = 0;
    for (const double l : loss) {
        if (l >= v) {
            sum += l;
            ++k;
        }
    }
    return {v, sum / static_cast<double>(k)};  // the maximum loss is always >= v, so k >= 1
}

VarEs normal_param(double mu, double sigma, double c) {
    check_c(c);
    if (!(sigma >= 0.0)) throw std::invalid_argument("normal_param: sigma must be >= 0");
    const double z = numerics::norm_inv(c);
    return {-mu + sigma * z, -mu + sigma * phi(z) / (1.0 - c)};
}

VarEs student_t_param(double mu, double scale, double nu, double c) {
    check_c(c);
    if (!(scale >= 0.0) || !(nu > 1.0)) throw std::invalid_argument("student_t_param: need scale >= 0 and nu > 1");
    const double t = numerics::student_t_inv(c, nu);
    const double logpdf = numerics::lgamma_(0.5 * (nu + 1.0)) - numerics::lgamma_(0.5 * nu) -
                          0.5 * std::log(nu * std::numbers::pi) - 0.5 * (nu + 1.0) * std::log1p(t * t / nu);
    const double es_std = std::exp(logpdf) * (nu + t * t) / ((nu - 1.0) * (1.0 - c));
    return {-mu + scale * t, -mu + scale * es_std};
}

VarEs cornish_fisher(double mu, double sigma, double skew, double exkurt, double c) {
    check_c(c);
    if (!(sigma >= 0.0)) throw std::invalid_argument("cornish_fisher: sigma must be >= 0");
    const double z = numerics::norm_inv(c), S = skew, K = exkurt;
    const double zcf = z + (z * z - 1.0) * S / 6.0 + (z * z * z - 3.0 * z) * K / 24.0 -
                       (2.0 * z * z * z - 5.0 * z) * S * S / 36.0;
    // Tail moments m_k = integral_z^inf x^k phi(x) dx.
    const double p = phi(z), m0 = 1.0 - c, m1 = p, m2 = z * p + m0, m3 = (z * z + 2.0) * p;
    const double tail = m1 + S / 6.0 * (m2 - m0) + K / 24.0 * (m3 - 3.0 * m1) - S * S / 36.0 * (2.0 * m3 - 5.0 * m1);
    return {-mu + sigma * zcf, -mu + sigma * tail / (1.0 - c)};
}

}  // namespace meridian::risk
