#include "meridian/eval/sharpe.hpp"

#include <qc/stats.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "meridian/numerics/special.hpp"

namespace meridian::eval {
namespace {
constexpr double kEulerGamma = 0.57721566490153286;
constexpr double kE = 2.71828182845904524;
// 1 - skew sr + (kurt - 1)/4 sr^2: (n - 1) times the asymptotic variance of the Sharpe estimator.
double sr_var_term(double sr, double skew, double kurt) { return 1.0 - skew * sr + 0.25 * (kurt - 1.0) * sr * sr; }
}  // namespace

SrStats sharpe_stats(std::span<const double> returns) {
    const std::size_t n = returns.size();
    if (n < 2) throw std::invalid_argument("sharpe_stats: need at least 2 returns");
    double sum = 0.0, lo = returns[0], hi = returns[0];
    for (const double r : returns) {
        if (!std::isfinite(r)) throw std::invalid_argument("sharpe_stats: non-finite return");
        sum += r;
        lo = std::min(lo, r);
        hi = std::max(hi, r);
    }
    const auto count = static_cast<std::int64_t>(n);
    if (lo == hi) return {0.0, 0.0, 3.0, count};  // exact test: rounding in the mean must not create a variance
    const double dn = static_cast<double>(n), mean = sum / dn;
    double m2 = 0.0, m3 = 0.0, m4 = 0.0;
    for (const double r : returns) {
        const double d = r - mean, d2 = d * d;
        m2 += d2;
        m3 += d2 * d;
        m4 += d2 * d2;
    }
    const double sd = std::sqrt(m2 / (dn - 1.0));
    m2 /= dn;
    m3 /= dn;
    m4 /= dn;
    return {mean / sd, m3 / (m2 * std::sqrt(m2)), m4 / (m2 * m2), count};
}

double psr(double sr, double sr0, std::int64_t n, double skew, double kurt) {
    if (n < 2) throw std::invalid_argument("psr: n must be at least 2");
    const double v = sr_var_term(sr, skew, kurt);
    if (!(v > 0.0)) return std::numeric_limits<double>::quiet_NaN();
    return qc::norm_cdf((sr - sr0) * std::sqrt(static_cast<double>(n - 1)) / std::sqrt(v));
}

double expected_max_sr(std::int64_t n_trials, double var_sr) {
    if (n_trials < 1) throw std::invalid_argument("expected_max_sr: n_trials must be at least 1");
    if (!(var_sr >= 0.0)) throw std::invalid_argument("expected_max_sr: var_sr must be non-negative");
    if (n_trials == 1) return 0.0;
    const double N = static_cast<double>(n_trials);
    // Phi^-1(1 - p) = -Phi^-1(p): avoids the cancellation in 1 - p for large N.
    const double z1 = -numerics::norm_inv(1.0 / N);
    const double z2 = -numerics::norm_inv(1.0 / (N * kE));
    return std::sqrt(var_sr) * ((1.0 - kEulerGamma) * z1 + kEulerGamma * z2);
}

double dsr(double sr, std::int64_t n, double skew, double kurt, std::int64_t n_trials, double var_sr_trials) {
    return psr(sr, expected_max_sr(n_trials, var_sr_trials), n, skew, kurt);
}

double min_trl(double sr, double sr0, double skew, double kurt, double prob) {
    if (!(prob >= 0.5 && prob < 1.0)) throw std::invalid_argument("min_trl: prob must be in [0.5, 1)");
    if (!(sr > sr0)) return std::numeric_limits<double>::infinity();
    const double ratio = numerics::norm_inv(prob) / (sr - sr0);
    return 1.0 + sr_var_term(sr, skew, kurt) * ratio * ratio;
}

}  // namespace meridian::eval
