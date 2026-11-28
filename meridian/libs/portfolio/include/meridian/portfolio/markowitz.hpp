// Single-period mean-variance optimisation on top of the numerics QP.
#pragma once
#include <vector>

#include "meridian/portfolio/constraints.hpp"

namespace meridian::portfolio {

// min 1/2 w' cov w under the constraints.
[[nodiscard]] Solution min_variance(const numerics::Mat& cov, const Constraints& c);
// cov^{-1} 1 / (1' cov^{-1} 1). Throws std::invalid_argument if cov is not SPD.
[[nodiscard]] numerics::Vec min_variance_closed_form(const numerics::Mat& cov);
// max mu'w - (risk_aversion / 2) w' cov w. Throws std::invalid_argument if risk_aversion <= 0.
[[nodiscard]] Solution mean_variance(const numerics::Vec& mu, const numerics::Mat& cov, double risk_aversion,
                                     const Constraints& c);
// Maximises (mu - rf 1)'w / sqrt(w' cov w) by the Cornuejols-Tutuncu homogenisation y = kappa w. The constraints
// must include the budget with budget_value > 0 (std::invalid_argument otherwise). PrimalInfeasible if no feasible
// portfolio has a positive excess return; DualInfeasible if the supremum is only approached by unbounded leverage.
[[nodiscard]] Solution max_sharpe(const numerics::Vec& mu, const numerics::Mat& cov, double rf, const Constraints& c);
// `points` minimum-variance portfolios with mu'w >= target. The first is min_variance; targets rise linearly to the
// largest feasible return. If the return is unbounded the top target is max(budget * max mu, min-var return +
// |budget| * (max mu - min mu)). Throws std::invalid_argument if points < 1.
[[nodiscard]] std::vector<Solution> efficient_frontier(const numerics::Vec& mu, const numerics::Mat& cov,
                                                       const Constraints& c, int points);

}  // namespace meridian::portfolio
