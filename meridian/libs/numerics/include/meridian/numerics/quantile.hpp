// One sample-quantile convention for the whole platform: Hyndman-Fan type 7 (linear interpolation, NumPy default).
#pragma once
#include <vector>

namespace meridian::numerics {

// h = (n-1) p; result = x[floor h] + (h - floor h)(x[floor h + 1] - x[floor h]) on the sorted sample.
// p = 0 gives the minimum and p = 1 the maximum. Throws std::invalid_argument if x is empty, p is outside [0, 1]
// or any x is NaN.
[[nodiscard]] double quantile_type7(std::vector<double> x, double p);

}  // namespace meridian::numerics
