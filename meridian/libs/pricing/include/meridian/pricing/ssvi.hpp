// SSVI (Gatheral-Jacquier 2014): w(k, theta) = theta/2 (1 + rho phi(theta) k + sqrt((phi(theta) k + rho)^2 + 1 - rho^2))
// with the power-law function phi(theta) = eta / (theta^gamma (1 + theta)^(1 - gamma)) (their eq. 4.5).
#pragma once
#include <span>
#include <vector>

#include "meridian/pricing/svi.hpp"

namespace meridian::pricing {

struct SsviParams {
    double rho, eta, gamma;
};

[[nodiscard]] double ssvi_phi(const SsviParams& p, double theta);
[[nodiscard]] double ssvi_w(const SsviParams& p, double theta, double k);
[[nodiscard]] double ssvi_dw(const SsviParams& p, double theta, double k);     // dw/dk
[[nodiscard]] double ssvi_d2w(const SsviParams& p, double theta, double k);    // d2w/dk2
[[nodiscard]] double ssvi_g(const SsviParams& p, double theta, double k);      // Durrleman g of the slice
// The slice at ATM total variance theta as a raw SVI: b = theta phi / 2, m = -rho / phi, sigma = sqrt(1 - rho^2) / phi,
// a = theta (1 - rho^2) / 2. Exact (identical w for every k).
[[nodiscard]] SviRaw ssvi_to_raw(const SsviParams& p, double theta);

// Gatheral-Jacquier Theorem 4.2 butterfly condition at one theta, for any phi value:
// theta phi (1 + |rho|) < 4 and theta phi^2 (1 + |rho|) <= 4. SUFFICIENT, not necessary.
[[nodiscard]] bool ssvi_butterfly_condition(double theta, double phi, double rho);
// Theorem 4.1 calendar condition at one theta for the power-law phi: 0 <= d(theta phi)/dtheta < (1 + sqrt(1 - rho^2)) phi / rho^2.
[[nodiscard]] bool ssvi_calendar_condition(const SsviParams& p, double theta);
// Static-arbitrage sufficient condition for the whole power-law family, all theta > 0 (GJ Thm 4.2 applied to eq. 4.5):
// 0 < gamma <= 1/2, |rho| < 1, eta > 0 and eta (1 + |rho|) <= 2. For gamma > 1/2 theta phi^2 -> infinity as theta -> 0
// and the surface really has butterfly arbitrage at small theta (checked numerically, see LIMITS.md), whatever eta is.
// Sufficient only: parameters outside it may still be arbitrage-free.
[[nodiscard]] bool ssvi_sufficient_no_arb(const SsviParams& p);

// One calibration quote: slice ATM total variance theta, log-moneyness k and total variance w.
struct SsviQuote {
    double theta, k, w;
};
struct SsviFit {
    SsviParams params;
    double rmse;  // root mean square of (w_model - w)
    bool converged;
};
// Least squares in (atanh rho, ln eta, logit gamma) by Levenberg-Marquardt (three fixed starts). The thetas are inputs
// (e.g. the fitted ATM w of each maturity). Needs >= 3 quotes spanning >= 2 distinct thetas.
[[nodiscard]] SsviFit ssvi_calibrate(std::span<const SsviQuote> quotes);

}  // namespace meridian::pricing
