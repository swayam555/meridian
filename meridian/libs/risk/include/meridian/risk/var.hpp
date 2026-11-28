// Value at risk and expected shortfall. All numbers are reported as POSITIVE losses at confidence c (e.g. 0.99).
// Location parameters mu are means of the P&L (a positive mu lowers the loss).
#pragma once
#include <cstdint>
#include <span>

#include "meridian/numerics/linalg.hpp"

namespace meridian::risk {

struct VarEs {
    double var, es;
};

// Hyndman-Fan type-7 quantile of the losses (-pnl) at c; ES is the mean of the losses >= VaR.
// Throws std::invalid_argument for an empty sample or c outside (0, 1).
[[nodiscard]] VarEs historical(std::span<const double> pnl, double c);
// P&L ~ N(mu, sigma^2): VaR = -mu + sigma z_c, ES = -mu + sigma phi(z_c)/(1-c).
[[nodiscard]] VarEs normal_param(double mu, double sigma, double c);
// P&L = mu + scale * T_nu (scale is the t scale parameter, not the standard deviation; sd = scale sqrt(nu/(nu-2))).
// Needs nu > 1 for the ES.
[[nodiscard]] VarEs student_t_param(double mu, double scale, double nu, double c);
// Cornish-Fisher quantile z_cf = z + (z^2-1)S/6 + (z^3-3z)K/24 - (2z^3-5z)S^2/36 with S = skew, K = excess kurtosis.
// ES is the exact tail average of the (polynomial) z_cf(Z) over Z > z_c. Valid only while z_cf is monotone in z:
// outside that region the numbers are meaningless (not checked).
[[nodiscard]] VarEs cornish_fisher(double mu, double sigma, double skew, double exkurt, double c);
// Loss of the linear portfolio w'X with X ~ N(mu, cov), simulated with `paths` draws. Paths are generated in blocks
// of 1024, block b uses Philox stream b of `seed`, results are stored by path index and reduced serially, so the
// output is bit-identical for any `threads`. Needs cov SPD (std::invalid_argument otherwise).
[[nodiscard]] VarEs monte_carlo(const numerics::Vec& w, const numerics::Vec& mu, const numerics::Mat& cov, double c,
                                int paths, std::uint64_t seed, unsigned threads);

}  // namespace meridian::risk
