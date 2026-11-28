// Special functions. Accuracy is verified only over the ranges in the numerics tests (see LIMITS.md).
#pragma once
#include <complex>

namespace meridian::numerics {

[[nodiscard]] double norm_inv(double p);                     // Wichura AS241 (PPND16); -inf at 0, +inf at 1, NaN outside
[[nodiscard]] double erfi(double x);                         // imaginary error function erf(ix)/i
[[nodiscard]] double erfi_series(double x);                  // Maclaurin series (all terms positive); exposed for tests
[[nodiscard]] double erfi_asymptotic(double x);              // (2/sqrt(pi)) e^{x^2} D(x), Dawson asymptotic series, |x| > ~5
inline constexpr double kErfiSwitch = 6.0;                   // erfi uses the series for |x| <= kErfiSwitch
[[nodiscard]] double lgamma_(double x);                      // log |Gamma(x)|, thread-safe (no signgam); +inf at poles
[[nodiscard]] double tgamma_(double x);                      // Gamma(x) with sign; NaN at poles
[[nodiscard]] double rgamma_(double x);                      // 1/Gamma(x), 0 at the poles 0, -1, -2, ...
[[nodiscard]] double gamma_p(double a, double x);            // regularised lower incomplete gamma P(a, x), a > 0
[[nodiscard]] double gamma_q(double a, double x);            // 1 - P(a, x) without cancellation
[[nodiscard]] double chi2_cdf(double x, double k);
[[nodiscard]] double chi2_inv(double p, double k);           // Newton/bisection on gamma_p
[[nodiscard]] double beta_inc(double a, double b, double x); // regularised incomplete beta I_x(a, b)
[[nodiscard]] double student_t_cdf(double x, double nu);
[[nodiscard]] double student_t_inv(double p, double nu);
// Mittag-Leffler E_{alpha,beta}(z) = sum z^k / Gamma(alpha k + beta), alpha > 0, beta > 0. Power series for |z| <= 5
// (accuracy ~1e-13 relative for the tested cases) and, for real z < -5 with alpha <= 1, the Gorenflo-Mainardi
// asymptotic expansion. Any other |z| > 5 returns NaN: that range is untested.
[[nodiscard]] std::complex<double> mittag_leffler(double alpha, double beta, std::complex<double> z);
[[nodiscard]] double binomial(int n, int k);                 // exact for n <= 60 (exact integer arithmetic up to n = 120)

}  // namespace meridian::numerics
