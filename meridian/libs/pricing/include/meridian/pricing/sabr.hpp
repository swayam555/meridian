// SABR smile: Hagan et al. (2002) lognormal expansion, the Obloj (2008) correction, and calibration of (alpha, rho, nu)
// at fixed beta. dF = alpha F^beta dW1, d alpha = nu alpha dW2, d<W1,W2> = rho dt. F is the forward, T in years.
#pragma once
#include <span>

namespace meridian::pricing {

enum class SabrFormula { Hagan, Obloj };

// Black (lognormal) implied vol from Hagan et al. eq. (2.17a). Needs F, K, T, alpha > 0, beta in [0, 1], |rho| < 1,
// nu >= 0 (else std::invalid_argument). The ATM limit (K == F) is eq. (2.18); near ATM the z / x(z) factor switches to
// its Taylor series (|z| < 1e-5), so the function is continuous at K = F to rounding level.
[[nodiscard]] double sabr_iv_hagan(double F, double K, double T, double alpha, double beta, double rho, double nu);
// Same with Obloj's replacement of the leading factor (z uses (F^{1-b} - K^{1-b})/(1-b), the vol prefactor becomes
// nu ln(F/K) / x(z)); identical to Hagan for beta = 1, and the same T-correction bracket.
[[nodiscard]] double sabr_iv_obloj(double F, double K, double T, double alpha, double beta, double rho, double nu);
[[nodiscard]] double sabr_iv(SabrFormula f, double F, double K, double T, double alpha, double beta, double rho,
                             double nu);

struct SabrFit {
    double alpha, rho, nu;
    double rmse;       // root mean square of (model iv - iv) over the strikes
    bool converged;    // best LM run met a gradient/step criterion
};
// Least-squares fit of (alpha, rho, nu) to implied vols iv[i] at strikes K[i] (needs >= 3 strikes). Levenberg-
// Marquardt in (log alpha, atanh rho, log nu) from three deterministic starts (nu = 0.2, 0.6, 1.5); best cost wins.
[[nodiscard]] SabrFit sabr_calibrate(double F, double T, double beta, std::span<const double> K,
                                     std::span<const double> iv, SabrFormula f = SabrFormula::Hagan);

}  // namespace meridian::pricing
