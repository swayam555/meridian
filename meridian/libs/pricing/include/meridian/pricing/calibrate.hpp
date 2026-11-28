// Heston calibration by Levenberg-Marquardt on COS prices.
#pragma once
#include <span>
#include <vector>

#include "meridian/pricing/cf.hpp"
#include "meridian/pricing/cos.hpp"

namespace meridian::pricing {

struct HestonQuote {
    double T, K, price;   // maturity (years), strike, market price of the European option
    bool call = true;
};
struct HestonCalibConfig {
    CosConfig cos{256, 12.0, true};   // COS settings used for every model price (c4 in the interval)
    int max_iter = 200;
};
struct HestonCalibResult {
    HestonParams params;
    double rmse;          // root mean square price error at the solution
    int iterations, evaluations;
    bool converged;
};
// Minimises sum (cos_price(params) - price)^2 over (kappa, theta, sigma, rho, v0) in the coordinates
// (ln kappa, ln theta, ln sigma, atanh rho, ln v0) from x0 (all strictly inside the domain). Quotes may be in any
// order; the CF is built once per distinct maturity and cos_strip prices all strikes of a maturity together.
// Throws std::invalid_argument on fewer than 5 quotes or bad inputs.
[[nodiscard]] HestonCalibResult heston_calibrate(double S, double r, double q, std::span<const HestonQuote> quotes,
                                                 const HestonParams& x0, const HestonCalibConfig& cfg = {});

}  // namespace meridian::pricing
