// Fractional differencing (Lopez de Prado, AFML ch. 5, fixed-width window).
#pragma once
#include <span>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

// w_0 = 1, w_k = -w_{k-1} (d - k + 1) / k. Weights are appended while |w_k| >= threshold, so the list ends just before
// the first weight below the threshold. If threshold <= 0 the list ends before the first exact zero (integer d) and is
// capped at 100000 entries. d must be in [0, 2] (std::invalid_argument otherwise). d = 1 gives (1, -1).
[[nodiscard]] Vec ffd_weights(double d, double threshold);
// The first n weights, no truncation (integer d gives exact zeros after d + 1 entries).
[[nodiscard]] Vec ffd_weights_n(double d, int n);
// out[i] = sum_k w_k x[i + L - 1 - k], i = 0 .. n - L, with L = w.size(): only fully-windowed outputs, aligned to
// x[L - 1 ..]. Empty if x is shorter than w. d = 0 (w = (1)) returns x unchanged, d = 1 the first differences.
[[nodiscard]] Vec ffd_apply(std::span<const double> x, const Vec& w);

}  // namespace meridian::ml
