// Rough Heston (El Euch-Rosenbaum): characteristic function from the fractional Riccati equation, solved with the
// fractional Adams predictor-corrector (Diethelm-Ford-Freed). alpha = H + 1/2; alpha = 1 is classical Heston with
// kappa = lambda and vol-of-vol = nu. Price with cos_price (pass use_c4 = true).
//   D^alpha h = F(a, h) = (-a^2 - i a)/2 + (i a rho nu - lambda) h + nu^2 h^2 / 2,  I^{1-alpha} h(0) = 0
//   ln E[exp(i a ln(S_T/S_0))] = i a (r - q) T + theta lambda int_0^T h dt + v0 int_0^T F(a, h(t)) dt
#pragma once
#include <complex>
#include <memory>
#include <vector>

#include "meridian/pricing/cf.hpp"

namespace meridian::pricing {

struct RoughHestonParams {
    double alpha, lambda, theta, nu, rho, v0;
};

// Adams solution at T of the linear test equation D^alpha h = c - lambda h, h(0) = 0, with N uniform steps.
// Exact solution: c T^alpha E_{alpha, alpha+1}(-lambda T^alpha).
[[nodiscard]] std::complex<double> fractional_riccati_adams_test(double alpha, std::complex<double> c, double lambda,
                                                                 double T, int N);

// The Riccati solution h(a, t_j), t_j = j T / N, j = 0..N.
[[nodiscard]] std::vector<std::complex<double>> rough_heston_riccati(const RoughHestonParams& p, std::complex<double> a,
                                                                     double T, int N);

// LogCf of ln(S_T/S_0). Cost O(adams_steps^2) per phi(u). The explicit scheme is unstable when
// dt^alpha |dF/dh| / Gamma(alpha + 2) is large (large |u|), so phi(u) raises the step count above adams_steps until
// that number is at most 0.3, up to 8 * adams_steps (at least 1600); beyond that it returns 0 when |phi| is already
// negligible (< 1e-10) closer to the origin and throws std::runtime_error otherwise (see LIMITS.md).
// c1, c2, c4 come from a Cauchy integral of ln phi around 0.
// Needs alpha in (1/2, 1], lambda >= 0, theta, nu >= 0, |rho| <= 1, v0 >= 0, theta + v0 > 0, T > 0, adams_steps >= 2.
[[nodiscard]] std::unique_ptr<LogCf> rough_heston_cf(double r, double q, const RoughHestonParams& p, double T,
                                                     int adams_steps = 200);

}  // namespace meridian::pricing
