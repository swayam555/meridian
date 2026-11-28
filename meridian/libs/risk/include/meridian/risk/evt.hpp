// Peaks over threshold: GPD maximum likelihood (profile likelihood in theta = xi/beta, PWM start), Hill estimator.
#pragma once
#include <cstdint>
#include <span>

#include "meridian/risk/var.hpp"

namespace meridian::risk {

struct GpdFit {
    double xi, beta;
    double threshold;
    std::int64_t n_exceed, n;
};

// Threshold u = type-7 quantile of the losses at threshold_quantile; excesses are losses > u. MLE from the 1-D profile
// likelihood (grid scan around the PWM start, then Brent). Needs at least 20 exceedances.
[[nodiscard]] GpdFit pot_fit(std::span<const double> losses, double threshold_quantile);
// Probability-weighted-moment estimate (Hosking-Wallis 1987) from the excesses; exposed for tests.
[[nodiscard]] GpdFit pot_pwm(std::span<const double> losses, double threshold_quantile);
// VaR_c = u + beta/xi (((n/N_u)(1-c))^{-xi} - 1); ES = VaR/(1-xi) + (beta - xi u)/(1-xi); ES = +inf for xi >= 1.
// Needs c > 1 - N_u/n (a quantile inside the tail model).
[[nodiscard]] VarEs pot_var_es(const GpdFit& f, double c);
// Hill (1975): mean of ln X_(i), i = 1..k, minus ln X_(k+1), on descending order statistics; estimates xi = 1/alpha.
// Needs 1 <= k < n and positive observations among the top k+1.
[[nodiscard]] double hill_estimator(std::span<const double> losses, int k);

}  // namespace meridian::risk
