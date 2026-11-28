// Kelly criterion: binary bet, Gaussian single asset, and multi-asset under constraints.
#pragma once
#include "meridian/portfolio/constraints.hpp"

namespace meridian::portfolio {

// max(0, (b p - (1 - p)) / b): the stake fraction for win probability p and net odds b. 0 when there is no edge.
// Throws std::invalid_argument unless 0 <= p <= 1 and b > 0.
[[nodiscard]] double kelly_binary(double p, double b);
// p ln(1 + b f) + (1 - p) ln(1 - f); -inf if a possible outcome leaves no wealth.
[[nodiscard]] double kelly_growth_binary(double p, double b, double f);
// mu_excess / sigma^2. Throws std::invalid_argument unless sigma > 0.
[[nodiscard]] double kelly_gaussian(double mu_excess, double sigma);
// f mu - f^2 sigma^2 / 2.
[[nodiscard]] double kelly_growth_gaussian(double mu_excess, double sigma, double f);
// Fractional Kelly as risk-averse mean-variance: max mu'w - w' cov w / (2 fraction) under the constraints, so the
// unconstrained answer is fraction * cov^{-1} mu. Constraints::budget defaults to true; clear it for classic Kelly.
// Throws std::invalid_argument unless fraction > 0.
[[nodiscard]] Solution kelly_multi(const numerics::Vec& mu_excess, const numerics::Mat& cov, double fraction,
                                   const Constraints& c);

}  // namespace meridian::portfolio
