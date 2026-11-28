// Augmented Dickey-Fuller test with MacKinnon critical values and p-values (ARCHITECTURE 6.13).
//   dy_t = [a + b t] + g y_{t-1} + sum_{i=1..p} d_i dy_{t-i} + e_t,   statistic = g_hat / se(g_hat).
// Critical values are MacKinnon (2010) response surfaces CV(T) = b_inf + b1/T + b2/T^2 + b3/T^3; the p-value is the
// MacKinnon (1994) approximation. Both are asymptotic-surface results: small samples and breaks make them unreliable.
#pragma once
#include <cstdint>
#include <span>

namespace meridian::alpha {

enum class Trend { None, Const, ConstTrend };

struct AdfResult {
    double stat = 0.0;           // t-ratio of y_{t-1}
    double pvalue_approx = 1.0;  // MacKinnon (1994) surface; 0 / 1 outside its range
    int lags = 0;                // lagged differences used
    double crit1 = 0.0, crit5 = 0.0, crit10 = 0.0;  // response-surface critical values at the regression sample size
    int nobs = 0;                // rows of the final regression
};

// Lag choice: p in 0..max_lags minimises AIC (or BIC) on the common sample of rows t = max_lags + 1 .. n - 1; ties go
// to the smaller p. The statistic is then recomputed on all rows available for the chosen p. max_lags < 0 uses the
// Schwert rule floor(12 (n/100)^(1/4)), capped at (n - 1) / 2 - ntrend - 1 (ntrend = deterministic columns).
// Throws std::invalid_argument if y is too short (fewer than 20 + ... usable rows) or not finite.
[[nodiscard]] AdfResult adf(std::span<const double> y, Trend trend, int max_lags = -1, bool aic = true);

// Fixed lag length p >= 0 (no selection), all rows t = p + 1 .. n - 1.
[[nodiscard]] AdfResult adf_fixed(std::span<const double> y, Trend trend, int lags);

// MacKinnon (2010) critical value for `level` in {0.01, 0.05, 0.10} and n_vars = 1 (ADF) .. 6 (Engle-Granger with
// n_vars - 1 regressors; only Trend::Const and ConstTrend have n_vars > 1). n <= 0 gives the asymptotic value.
// Throws std::invalid_argument for another level, a NaN table entry or n_vars outside 1..6.
[[nodiscard]] double adf_critical(Trend trend, double level, std::int64_t n, int n_vars = 1);

// MacKinnon (1994) approximate p-value of the statistic (the left tail is the rejection region).
[[nodiscard]] double adf_pvalue(double stat, Trend trend, int n_vars = 1);

}  // namespace meridian::alpha
