// Raw SVI (Gatheral 2004; Gatheral-Jacquier 2014): total variance w(k) = a + b (rho (k - m) + sqrt((k - m)^2 + sigma^2))
// in the log-moneyness k = ln(K / F). Slice calibration is the quasi-explicit method of Zeliade (2009).
#pragma once
#include <cstdint>
#include <span>

namespace meridian::pricing {

struct SviRaw {
    double a, b, rho, m, sigma;
};

[[nodiscard]] double svi_w(const SviRaw& p, double k);     // total variance
[[nodiscard]] double svi_dw(const SviRaw& p, double k);    // dw/dk
[[nodiscard]] double svi_d2w(const SviRaw& p, double k);   // d2w/dk2
// Durrleman's butterfly function g(k) = (1 - k w'/(2w))^2 - w'^2/4 (1/w + 1/4) + w''/2; g >= 0 for all k (with w > 0)
// is equivalent to a non-negative risk-neutral density of the slice. Returns NaN where w <= 0.
[[nodiscard]] double svi_g(const SviRaw& p, double k);
// Same from the three derivatives (used by SSVI too).
[[nodiscard]] double durrleman_g(double k, double w, double w1, double w2);
// Basic domain check: b >= 0, |rho| < 1, sigma > 0, and a + b sigma sqrt(1 - rho^2) >= 0 (w >= 0 everywhere).
[[nodiscard]] bool svi_valid(const SviRaw& p);

struct SviFit {
    SviRaw params;
    double rmse;  // root mean square of w_model - w over the quotes
};
// Zeliade quasi-explicit calibration: for fixed (m, sigma) the model is linear in (a, d = b rho sigma, c = b sigma) and
// is solved exactly by an active-set QP on the Zeliade domain (0 <= a <= max w, |d| <= c <= 4 sigma, |d| <= 4 sigma - c);
// the outer 2-D problem in (m, ln sigma) is solved by Nelder-Mead from 9 fixed + 3 seeded random starts, and the best
// result is polished by Levenberg-Marquardt on all five parameters. Needs >= 5 distinct k; k ascending not required.
// Deterministic for a given seed (core-free: qc::RngStream, purpose 15).
[[nodiscard]] SviFit svi_fit(std::span<const double> k, std::span<const double> w, std::uint64_t seed);
[[nodiscard]] inline SviRaw svi_calibrate(std::span<const double> k, std::span<const double> w, std::uint64_t seed) {
    return svi_fit(k, w, seed).params;
}

}  // namespace meridian::pricing
