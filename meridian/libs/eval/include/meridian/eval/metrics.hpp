// Basic performance metrics.
#pragma once
#include <span>

namespace meridian::eval {

// Largest peak-to-trough fall, max_t (max_{s <= t} equity[s] - equity[t]), in equity units (NOT a fraction).
// 0 for an empty or non-decreasing curve. Throws std::invalid_argument on a non-finite value.
[[nodiscard]] double max_drawdown(std::span<const double> equity);

// sr_per_period * sqrt(periods_per_year); the iid square-root-of-time rule.
// Throws std::invalid_argument if periods_per_year is not positive.
[[nodiscard]] double annualise_sr(double sr_per_period, double periods_per_year);

}  // namespace meridian::eval
