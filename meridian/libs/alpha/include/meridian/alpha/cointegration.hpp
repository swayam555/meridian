// Engle-Granger two-step test and Johansen trace / maximum-eigenvalue tests (ARCHITECTURE 6.13).
// Critical values come from MacKinnon (2010) response surfaces (EG) and MacKinnon-Haug-Michelis (1999) tables
// (Johansen, up to 12 variables); the Osterwald-Lenum (1992) numbers differ from them by simulation error.
#pragma once
#include <span>
#include <vector>

#include "meridian/alpha/adf.hpp"
#include "meridian/numerics/linalg.hpp"

namespace meridian::alpha {

struct EgResult {
    double beta = 0.0, alpha = 0.0;  // y = alpha + beta x + u
    AdfResult resid_adf;             // ADF (no deterministic terms) on u; its crit1/5/10 and p-value are the EG ones
    double crit5 = 0.0;              // EG 5% critical value (2 variables, constant) at the residual sample size
    std::vector<double> resid;       // u
};
// Test is not symmetric in (y, x): call it both ways when the direction is unclear. Lags: AIC with Schwert maximum.
// Throws std::invalid_argument for size mismatch, n < 30 or a constant x.
[[nodiscard]] EgResult engle_granger(std::span<const double> y, std::span<const double> x);

struct JohansenResult {
    std::vector<double> eig;       // squared canonical correlations, descending
    std::vector<double> trace;     // trace[r] tests rank <= r against rank > r
    std::vector<double> max_eig;   // max_eig[r] tests rank = r against rank = r + 1
    numerics::Mat vectors;         // k x k, column j = cointegrating vector for eig[j], normalised v' S_kk v = I
    int rank5 = 0;                 // first r whose trace statistic is below the 95% critical value
    std::vector<double> trace_cv95, max_cv95;  // MacKinnon-Haug-Michelis 95% critical values (same indexing)
};
// Y is T x k (k <= 12). `lags` = number of lagged differences in the VECM (k_ar_diff, i.e. VAR order minus one).
// Trend::None: no deterministic term; Const: levels are demeaned (unrestricted constant); ConstTrend: levels are
// detrended linearly (this is statsmodels' det_order = 1). Every deterministic choice follows statsmodels
// coint_johansen exactly. Throws std::invalid_argument if the sample is too short, k is out of range or S_00 / S_kk
// is not positive definite.
[[nodiscard]] JohansenResult johansen(const numerics::Mat& Y, int lags, Trend trend);

// 90 / 95 / 99% critical value (level index 0 / 1 / 2) for `n_minus_r` remaining variables (1..12).
[[nodiscard]] double johansen_critical(bool trace, Trend trend, int n_minus_r, int level_index);

}  // namespace meridian::alpha
