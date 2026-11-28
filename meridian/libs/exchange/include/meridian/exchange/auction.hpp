// The uncross price rule (ARCHITECTURE 6.4 rule 11) as a free function on aggregated demand / supply curves.
#pragma once
#include <span>

#include "meridian/exchange/types.hpp"

namespace meridian::exchange {

// Limit quantity (visible + hidden) resting at one price.
struct AuctionLevel {
    Px px = 0;
    Qty buy = 0, sell = 0;
};
struct UncrossResult {
    Px px = kNoPx;  // kNoPx when nothing can execute
    Qty paired = 0;
    Qty imbalance = 0;  // |D(px) - S(px)|
    Side imb_side = Side::Buy;  // the surplus side; Buy when balanced
};

// `ascending` must be strictly increasing in price; entries with buy == sell == 0 are not candidates. Market orders
// count at every price. Sums saturate at the Qty maximum.
UncrossResult uncross_price(std::span<const AuctionLevel> ascending, Qty market_buy, Qty market_sell, Px ref_px);

}  // namespace meridian::exchange
