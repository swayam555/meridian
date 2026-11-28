// Integer fee schedule (ARCHITECTURE 6.8). Fees are micro tick-lots (1e-6), positive = paid, negative = rebate.
#pragma once
#include <cstdint>

#include "meridian/core/types.hpp"

namespace meridian::backtest {

struct FeeSchedule {
    std::int64_t maker_micro_per_lot = 0;
    std::int64_t taker_micro_per_lot = 0;  // negative = rebate
    std::int64_t maker_mbps = 0, taker_mbps = 0;  // milli-basis-points of notional (1 mbps = 1e-7)
    std::int64_t min_fee_micro = 0;               // floor on a positive fee; rebates and zero fees are not floored
};

// per-lot part + notional * mbps * 1e-7 (in micro tick-lots: notional * mbps / 10), the SUM truncated toward zero.
// A fee that is positive before truncation is then raised to min_fee_micro. Arithmetic in 128 bits: no overflow.
Cash fee_micro(const FeeSchedule&, Px px, Qty qty, bool maker);

}  // namespace meridian::backtest
