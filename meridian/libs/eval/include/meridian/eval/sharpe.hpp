// Sharpe ratio statistics: PSR, expected maximum Sharpe, DSR, MinTRL (Bailey and Lopez de Prado). ARCHITECTURE 6.9.
// All Sharpe ratios here are PER PERIOD (not annualised) and kurtosis is NON-excess (normal = 3).
// Assumes iid returns; serial correlation is not corrected.
#pragma once
#include <cstdint>
#include <span>

namespace meridian::eval {

struct SrStats {
    double sr, skew, kurt;  // per period; kurt is NON-excess (normal = 3)
    std::int64_t n;
};

// sr = mean / sample sd (n - 1); skew and kurt are the 1/n standardised third and fourth moments.
// A constant series has no Sharpe ratio; by convention it returns sr = 0, skew = 0, kurt = 3.
// Throws std::invalid_argument if fewer than 2 observations or any value is not finite.
[[nodiscard]] SrStats sharpe_stats(std::span<const double> returns);

// Phi((sr - sr0) sqrt(n - 1) / sqrt(1 - skew sr + (kurt - 1)/4 sr^2)).
// Throws std::invalid_argument if n < 2. NaN if the variance term under the root is not positive.
[[nodiscard]] double psr(double sr, double sr0, std::int64_t n, double skew, double kurt);

// sqrt(var_sr) * [(1 - gamma) Phi^-1(1 - 1/N) + gamma Phi^-1(1 - 1/(N e))]. Returns 0 for N = 1 (a single trial has
// no selection bias; the formula itself diverges there). Throws std::invalid_argument if N < 1 or var_sr < 0.
[[nodiscard]] double expected_max_sr(std::int64_t n_trials, double var_sr);

// psr(sr, expected_max_sr(n_trials, var_sr_trials), n, skew, kurt).
[[nodiscard]] double dsr(double sr, std::int64_t n, double skew, double kurt, std::int64_t n_trials,
                         double var_sr_trials);

// Minimum track record length in periods: 1 + (1 - skew sr + (kurt - 1)/4 sr^2) (z_prob / (sr - sr0))^2.
// +inf if sr <= sr0. Throws std::invalid_argument unless prob is in [0.5, 1).
[[nodiscard]] double min_trl(double sr, double sr0, double skew, double kurt, double prob = 0.95);

}  // namespace meridian::eval
