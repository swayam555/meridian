#include "meridian/backtest/fees.hpp"

namespace meridian::backtest {

Cash fee_micro(const FeeSchedule& f, Px px, Qty qty, bool maker) {
    using I = __int128;
    const I per_lot = maker ? f.maker_micro_per_lot : f.taker_micro_per_lot;
    const I mbps = maker ? f.maker_mbps : f.taker_mbps;
    // 1 mbps = 1e-7 of notional; micro tick-lots = notional * mbps * 1e-7 * 1e6 = notional * mbps / 10.
    // Work in tenths so the total truncates once (C++ division truncates toward zero).
    const I tenths = per_lot * qty * 10 + static_cast<I>(px) * qty * mbps;
    I fee = tenths / 10;
    if (tenths > 0 && fee < f.min_fee_micro) fee = f.min_fee_micro;
    return static_cast<Cash>(fee);
}

}  // namespace meridian::backtest
