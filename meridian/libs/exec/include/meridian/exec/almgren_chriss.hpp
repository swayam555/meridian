// Almgren-Chriss (2000) optimal execution: continuous trajectory, exact discrete solution, cost and frontier.
// Moved from orderflow-lab (ofl) and extended: the discrete trajectory is the exact solution of the discrete
// Euler-Lagrange equations (cosh relation), with a series branch for small kappa*T and an overflow-safe branch for
// large kappa*T. Units are the caller's: X shares over T seconds, sigma price/sqrt(s), eta price per (share/s),
// gamma price per share (permanent), epsilon price (fixed half-spread cost per share), lambda risk aversion.
#pragma once
#include <span>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::exec {

struct AcParams {
    double X, T;
    int N;
    double sigma, eta, gamma, lambda;
    double epsilon = 0.0;
};
struct Schedule {
    std::vector<double> holdings;  // x_0 .. x_N (x_0 = X remaining to trade, x_N = 0)
    std::vector<double> trades;    // n_1 .. n_N, n_k = x_{k-1} - x_k
};
struct AcCost {
    double mean, var;
};

// Switch point of the small-kappa*T series branch.
inline constexpr double kAcSeriesSwitch = 0.05;
// sinh(kappa * t_rem) / sinh(kappa * T) by its two branches (exposed for the branch-agreement test).
[[nodiscard]] double ac_sinh_ratio_series(double kappa, double t_rem, double T);
[[nodiscard]] double ac_sinh_ratio_direct(double kappa, double t_rem, double T);  // exp form, no overflow
[[nodiscard]] double ac_sinh_ratio(double kappa, double t_rem, double T);        // picks by kappa*T

// Throws std::invalid_argument on N < 1, T <= 0, X < 0, sigma < 0, lambda < 0, or eta_tilde = eta - gamma*tau/2 <= 0.
// Continuous: x(t) = X sinh(kappa (T - t)) / sinh(kappa T), kappa^2 = lambda sigma^2 / eta, sampled at t_k = k T / N.
[[nodiscard]] Schedule ac_continuous(const AcParams&);
// Discrete: cosh(kappa~ tau) = 1 + lambda sigma^2 tau^2 / (2 eta~), eta~ = eta - gamma tau / 2; lambda = 0 gives TWAP.
[[nodiscard]] Schedule ac_discrete(const AcParams&);
// Reference: the discrete first-order conditions solved by the Thomas algorithm.
[[nodiscard]] Schedule ac_discrete_tridiagonal(const AcParams&);
// kappa~ of the discrete solution (1/s).
[[nodiscard]] double ac_kappa_discrete(const AcParams&);
// E[cost] = gamma X^2 / 2 + epsilon sum |n_k| + (eta~ / tau) sum n_k^2,  Var[cost] = sigma^2 tau sum x_k^2 (k = 1..N).
[[nodiscard]] AcCost ac_cost(const AcParams&, const Schedule&);
// One discrete-optimal schedule per risk aversion (same X, T, N, ...), each evaluated with ac_cost.
[[nodiscard]] std::vector<AcCost> ac_frontier(const AcParams&, std::span<const double> lambdas);
// Risk aversion lambda for which the discrete kappa~ * T equals kappaT (other fields of base are used).
[[nodiscard]] double ac_lambda_for_kappaT(const AcParams& base, double kappaT);
// Cumulative rounding of child orders so that the result sums to X exactly (ofl round_schedule).
[[nodiscard]] std::vector<Qty> round_schedule(std::span<const double> n, Qty X);

}  // namespace meridian::exec
