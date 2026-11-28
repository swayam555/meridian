// 1-D Black-Scholes finite differences: Crank-Nicolson in log-space with Rannacher start-up; American exercise by a
// penalty method (Forsyth-Vetzal 2002). Constant coefficients only.
#pragma once

namespace meridian::pricing {

struct PdeConfig {
    int nS = 400;             // intervals in x = ln(S/K)
    int nT = 200;             // time steps
    double S_max_mult = 4.0;  // minimum half-width of the grid is ln(S_max_mult) (and at least 6 sigma sqrt(T))
    int rannacher_steps = 2;  // each of the first k steps is replaced by two fully implicit half steps
};

// Price at (S, t = 0). The grid has the strike on a node, the initial condition is the cell-averaged payoff and the
// spot is read by 4-point (cubic) interpolation.
// Boundaries: Dirichlet, max(0, +-(S e^{-q tau} - K e^{-r tau})) (and at least the payoff for American options).
// American: at each step (I - theta dt L) u - P (g - u) = rhs, P = 1e8 on the active set u < g, iterated until the
// active set is unchanged. Needs S, K, T, sigma > 0, nS >= 8, nT >= 1.
[[nodiscard]] double pde_price_1d(double S, double K, double T, double r, double q, double sigma, bool call,
                                  bool american, const PdeConfig& cfg = {});

}  // namespace meridian::pricing
