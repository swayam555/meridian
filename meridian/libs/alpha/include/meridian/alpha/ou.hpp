// Ornstein-Uhlenbeck fitting and Bertram (2010) optimal bands (ARCHITECTURE 6.13).
//   dX = theta (mu - X) dt + sigma dW,   X_{t+dt} = mu + (X_t - mu) e^{-theta dt} + eps,  Var eps = sigma^2 (1 - e^{-2 theta dt}) / (2 theta).
#pragma once
#include <cstdint>
#include <span>
#include <vector>

#include <qc/rng.hpp>

namespace meridian::alpha {

struct OuFit {
    double theta = 0.0, mu = 0.0, sigma = 0.0, half_life = 0.0, se_theta = 0.0;  // per unit of dt
    bool ok = false;  // false when the AR(1) slope b is outside (0, 1): the series is not mean reverting
};
// Exact (conditional) maximum likelihood of the Gaussian AR(1) x_{t+1} = a + b x_t + e: b, a by OLS, sigma_e^2 = RSS / N
// (MLE divisor), theta = -ln(b) / dt, mu = a / (1 - b), sigma^2 = sigma_e^2 2 theta / (1 - b^2), half-life = ln 2 / theta.
// se_theta = se(b) / (b dt) (delta method, OLS se with divisor N - 2). theta is biased upward in short samples
// (E[b_hat] ~ b - (1 + 3b)/n). Throws std::invalid_argument if dt <= 0, n < 10 or x is constant.
[[nodiscard]] OuFit ou_fit(std::span<const double> x, double dt);

// n values on the grid dt, exact transition, X_0 drawn from the stationary law.
[[nodiscard]] std::vector<double> ou_simulate(double theta, double mu, double sigma, double dt, std::int64_t n,
                                              qc::RngStream& rng);

struct BertramBands {
    double entry = 0.0, exit = 0.0;           // upper band (sell the spread) and lower band (buy it back); mirror trade has the same value
    double expected_return_per_time = 0.0;   // (entry - exit - cost) / E[cycle time], in units of X per unit of time
    double expected_cycle_time = 0.0;        // renewal time of one round trip (entry -> exit -> entry)
};
// Maximises R(d) = (2 d - c) / E[T](d) over the symmetric bands mu +/- d, with
// E[T] = (pi/theta) [erfi((hi - mu) sqrt(theta)/sigma) - erfi((lo - mu) sqrt(theta)/sigma)] (Bertram 2010, via a secondary
// source). `cost` is the round-trip cost c in X units and must be > 0 (c = 0 gives d -> 0). Throws std::invalid_argument if
// the fit is not ok, cost <= 0 or the cost is so large that erfi overflows (c sqrt(theta)/sigma > 40).
[[nodiscard]] BertramBands bertram_optimal(const OuFit&, double cost);

// E[T] for arbitrary bands lo < hi (the renewal cycle: lo -> hi -> lo), and the return rate (hi - lo - cost) / E[T].
[[nodiscard]] double bertram_cycle_time(const OuFit&, double lo, double hi);
[[nodiscard]] double bertram_return_rate(const OuFit&, double lo, double hi, double cost);

}  // namespace meridian::alpha
