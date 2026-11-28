// Implementation shortfall (Perold 1988) decomposition, in tick-lots. Cost is positive when worse than paper.
#pragma once
#include <vector>

#include "meridian/backtest/strategy.hpp"
#include "meridian/core/types.hpp"

namespace meridian::exec {

// With s = +1 for a buy and -1 for a sell, Q_e the filled quantity, target the intended quantity:
//   delay           = s (arrival - decision) Q_e
//   impact_timing   = s sum_i q_i (fill_px_i - arrival)
//   opportunity     = s (end - decision) (target - Q_e)
//   fees            = sum of fill fees / 1e6 (FillReport fees are micro tick-lots; rebates are negative)
//   total           = ((delay + impact_timing) + opportunity) + fees, which also equals
//                     s [sum_i q_i fill_px_i - Q_e decision + (target - Q_e)(end - decision)] + fees.
// The three price components are integers (exact in double below 2^53).
struct IsBreakdown {
    double delay, impact_timing, opportunity, fees, total;
};
[[nodiscard]] IsBreakdown implementation_shortfall(Side, Px decision_px, Px arrival_px, Px end_px, Qty target,
                                                   const std::vector<backtest::FillReport>& fills);

}  // namespace meridian::exec
