// Cox-Ross-Rubinstein binomial tree, European and American.
#pragma once

namespace meridian::pricing {

// O(steps^2) time, O(steps) memory. Converges at O(1/steps) with odd/even oscillation. Needs sigma > 0, steps >= 1.
// For American calls with q = 0 the early-exercise premium is zero and the tree reproduces the European value.
[[nodiscard]] double crr_price(double S, double K, double T, double r, double q, double sigma, int steps, bool call,
                               bool american);

}  // namespace meridian::pricing
