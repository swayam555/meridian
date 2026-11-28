// GARCH(1,1) (Gaussian QMLE, zero mean) and EWMA variance.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace meridian::risk {

struct Garch11 {
    double omega, alpha, beta;
    double loglik;     // Gaussian log-likelihood at the parameters (garch_fit fills it; 0 elsewhere)
    int iters;         // Nelder-Mead iterations over all starts
    bool converged;
};

// Zero-mean Gaussian QMLE. The data are rescaled to unit sample variance for the search, then omega is scaled back.
// Parameters are searched as omega = exp(u0), persistence = logistic(u1) < 1, alpha = persistence * logistic(u2).
// Needs at least 20 observations with positive variance (std::invalid_argument otherwise).
[[nodiscard]] Garch11 garch_fit(std::span<const double> r);
// Conditional variances h_t, t = 0..n-1: h_0 = mean(r^2), h_t = omega + alpha r_{t-1}^2 + beta h_{t-1}.
[[nodiscard]] std::vector<double> garch_filter(const Garch11& p, std::span<const double> r);
// Gaussian log-likelihood -1/2 sum(ln 2 pi + ln h_t + r_t^2/h_t) of r under the filtered variances.
[[nodiscard]] double garch_loglik(const Garch11& p, std::span<const double> r);
// n returns from stream 0 of `seed`; h_0 = omega/(1-alpha-beta) (needs alpha + beta < 1).
[[nodiscard]] std::vector<double> garch_simulate(const Garch11& p, std::int64_t n, std::uint64_t seed);
// v_0 = init_var, v_t = lambda v_{t-1} + (1-lambda) r_{t-1}^2. Output has one entry per return (v_t uses r up to t-1).
[[nodiscard]] std::vector<double> ewma_var(std::span<const double> r, double lambda, double init_var);

}  // namespace meridian::risk
