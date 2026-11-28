// Characteristic functions of Y = ln(S_T / S_0) under the risk-neutral measure (drift included):
// phi(u) = E[exp(i u Y)], so phi(-i) = exp((r - q) T). Cumulants c1, c2, c4 are those of Y and set the COS interval.
#pragma once
#include <complex>
#include <memory>

namespace meridian::pricing {

class LogCf {
  public:
    virtual ~LogCf() = default;
    // u may be complex (Lewis evaluates at u - i/2); the domain of analyticity is model specific.
    [[nodiscard]] virtual std::complex<double> phi(std::complex<double> u) const = 0;
    [[nodiscard]] virtual double c1() const = 0;
    [[nodiscard]] virtual double c2() const = 0;
    [[nodiscard]] virtual double c4() const { return 0.0; }  // 0 means "not available" (Heston)
    [[nodiscard]] virtual double T() const = 0;
};

struct HestonParams {
    double kappa, theta, sigma, rho, v0;
};

// Black-Scholes: Y ~ N((r - q - sigma^2/2) T, sigma^2 T).
[[nodiscard]] std::unique_ptr<LogCf> bs_cf(double r, double q, double sigma, double T);
// Heston in the "little trap" form (Albrecher et al. 2007). c1 exact; c2 is the CORRECTED Fang-Oosterlee expression
// (term theta (4 e^{-kappa T} - 5) in place of theta (6 e^{-kappa T} - 7)). c4 is not available (returns 0).
// sigma < 1e-6 switches to the deterministic-variance limit. Throws std::invalid_argument for kappa, T, v0 <= 0 etc.
[[nodiscard]] std::unique_ptr<LogCf> heston_cf(double r, double q, const HestonParams& p, double T);
// Variance Gamma: Y = (r - q + omega) T + theta G_T + sigma W_{G_T}, G a gamma process of variance rate nu.
[[nodiscard]] std::unique_ptr<LogCf> vg_cf(double r, double q, double sigma, double theta, double nu, double T);
// CGMY with martingale correction; needs M > 1, G > 0, C > 0, Y < 2, Y != 0, 1 (|Y - 1| < 1e-9 is nudged by 1e-9).
[[nodiscard]] std::unique_ptr<LogCf> cgmy_cf(double r, double q, double C, double G, double M, double Y, double T);
// Merton jump diffusion: jumps in ln S ~ N(mu_j, sigma_j^2) at intensity lambda, compensated.
[[nodiscard]] std::unique_ptr<LogCf> merton_cf(double r, double q, double sigma, double lambda, double mu_j,
                                               double sigma_j, double T);

}  // namespace meridian::pricing
