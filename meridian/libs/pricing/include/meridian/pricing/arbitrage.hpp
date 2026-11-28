// Static-arbitrage diagnostics on SVI slices and surfaces, evaluated numerically on a finite log-moneyness grid.
#pragma once
#include <utility>
#include <vector>

#include "meridian/pricing/ssvi.hpp"
#include "meridian/pricing/svi.hpp"

namespace meridian::pricing {

struct ArbReport {
    bool butterfly_ok = true, calendar_ok = true;
    double min_g = 0.0;                  // smallest Durrleman g over all slices and grid points
    double max_calendar_violation = 0.0; // largest w_i(k) - w_{i+1}(k) over adjacent slices (<= 0 means none)
    std::vector<std::pair<double, double>> bad_points;  // (k, g) with g < -kButterflyTol (first 1000)
};
inline constexpr double kButterflyTol = 1e-10;   // g below -tol is a violation (g carries ~1e-14 rounding noise)
inline constexpr double kCalendarTol = 1e-12;    // w decrease above tol is a violation

// Butterfly check of one slice on n >= 2 equally spaced points in [k_lo, k_hi].
[[nodiscard]] ArbReport check_svi_slice(const SviRaw& s, double k_lo, double k_hi, int n);
// Slices at ascending maturities T (same sizes): butterfly on each slice plus calendar w_i(k) <= w_{i+1}(k).
[[nodiscard]] ArbReport check_surface(const std::vector<double>& T, const std::vector<SviRaw>& slices, double k_lo,
                                      double k_hi, int n);
// SSVI surface at ascending ATM total variances theta_i: butterfly and calendar on the exact SSVI slices.
[[nodiscard]] ArbReport check_ssvi(const SsviParams& p, const std::vector<double>& thetas, double k_lo, double k_hi, int n);

}  // namespace meridian::pricing
