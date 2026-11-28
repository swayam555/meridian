#include "meridian/exec/shortfall.hpp"

#include <stdexcept>

namespace meridian::exec {

IsBreakdown implementation_shortfall(Side side, Px decision_px, Px arrival_px, Px end_px, Qty target,
                                     const std::vector<backtest::FillReport>& fills) {
    if (target < 0) throw std::invalid_argument("implementation_shortfall: target must be >= 0");
    const std::int64_t s = side == Side::Buy ? 1 : -1;
    std::int64_t qe = 0, impact = 0;
    Cash fee_micro = 0;
    for (const backtest::FillReport& f : fills) {
        qe += f.qty, impact += f.qty * (f.px - arrival_px), fee_micro += f.fee;
    }
    if (qe > target) throw std::invalid_argument("implementation_shortfall: fills exceed the target");
    IsBreakdown b{};
    b.delay = static_cast<double>(s * (arrival_px - decision_px) * qe);
    b.impact_timing = static_cast<double>(s * impact);
    b.opportunity = static_cast<double>(s * (end_px - decision_px) * (target - qe));
    b.fees = static_cast<double>(fee_micro) / 1e6;
    b.total = ((b.delay + b.impact_timing) + b.opportunity) + b.fees;
    return b;
}

}  // namespace meridian::exec
