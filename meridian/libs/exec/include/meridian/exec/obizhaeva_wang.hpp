// Obizhaeva-Wang (2013) risk-neutral optimal execution with exponential resilience rho. Block-shaped book of unit
// depth: a trade of size x moves the price by x and the extra impact decays at rate rho.
#pragma once

namespace meridian::exec {

struct OwSolution {
    double x0, xT, rate;  // initial block, final block, continuous trading rate on (0, T)
};
// x0 = xT = X / (rho T + 2), rate = rho X / (rho T + 2). Throws std::invalid_argument for T <= 0 or rho <= 0.
[[nodiscard]] OwSolution ow_optimal(double X, double T, double rho);
// Expected cost of the 3-part schedule (block x0 at 0, rate u on (0,T), block xT at T) under impact kernel e^{-rho t}
// with unit depth: x0^2/2 + int_0^T D_t u dt + xT D_{T-} + xT^2/2, D the decaying extra impact.
[[nodiscard]] double ow_cost(double T, double rho, double x0, double rate, double xT);
// Cost of the optimal schedule, in closed form: X^2 / (rho T + 2).
[[nodiscard]] double ow_optimal_cost(double X, double T, double rho);

}  // namespace meridian::exec
