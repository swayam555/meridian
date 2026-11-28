// fees [H]: hand-computed integers. Fee = per-lot part + notional * mbps / 10 (micro tick-lots), truncated toward
// zero once on the total. All cases are exact integer arithmetic worked out by hand.
#include <qc/test.hpp>

#include "meridian/backtest/fees.hpp"

using namespace meridian;
using namespace meridian::backtest;

TEST_CASE("per-lot fees: maker rebate -2, taker 30") {
    FeeSchedule f;
    f.maker_micro_per_lot = -2, f.taker_micro_per_lot = 30;
    CHECK(fee_micro(f, 100, 10, true) == -20);   // -2 * 10
    CHECK(fee_micro(f, 100, 7, false) == 210);   // 30 * 7
    CHECK(fee_micro(f, 12345, 1, true) == -2);   // price does not matter without mbps
}

TEST_CASE("notional fees in mbps") {
    FeeSchedule f;
    f.taker_mbps = 25;
    f.maker_mbps = -15;
    CHECK(fee_micro(f, 10'000, 7, false) == 175'000);  // 70000 * 25 / 10
    CHECK(fee_micro(f, 100, 10, false) == 2'500);      // 1000 * 25 / 10
    // rebate with a fraction: 303 * (-15) / 10 = -454.5 -> -454 (toward zero, not -455)
    CHECK(fee_micro(f, 101, 3, true) == -454);
    // positive with a fraction: 101 * 3 * 25 / 10 = 757.5 -> 757
    CHECK(fee_micro(f, 101, 3, false) == 757);
}

TEST_CASE("rounding toward zero is applied once, to the total") {
    FeeSchedule f;
    f.maker_micro_per_lot = -2, f.maker_mbps = -3;
    // tenths = -2*3*10 + 105*3*(-3) = -60 - 945 = -1005 -> -100.5 -> -100
    CHECK(fee_micro(f, 105, 3, true) == -100);
    f.maker_micro_per_lot = 5, f.maker_mbps = -3;
    // tenths = 5*1*10 + 5*1*(-3) = 35 -> 3.5 -> 3
    CHECK(fee_micro(f, 5, 1, true) == 3);
    // opposite signs that cancel below one micro: tenths = 50 - 55 = -5 -> -0.5 -> 0
    f.maker_micro_per_lot = 5, f.maker_mbps = -1;
    CHECK(fee_micro(f, 55, 1, true) == 0);
}

TEST_CASE("minimum fee only lifts positive fees") {
    FeeSchedule f;
    f.taker_mbps = 1, f.min_fee_micro = 5;
    CHECK(fee_micro(f, 7, 1, false) == 5);      // tenths 7 > 0, truncates to 0, lifted to 5
    CHECK(fee_micro(f, 1000, 1, false) == 100);  // 1000 * 1 / 10 = 100 > 5
    f.maker_micro_per_lot = -2;
    CHECK(fee_micro(f, 7, 1, true) == -2);      // a rebate is never floored
    FeeSchedule zero;
    zero.min_fee_micro = 5;
    CHECK(fee_micro(zero, 100, 10, false) == 0);  // nothing charged, nothing floored
}

TEST_CASE("no overflow at large notionals") {
    FeeSchedule f;
    f.taker_mbps = 1'000;  // 1 bp
    // notional 1e12 tick-lots * 1e-4 = 1e8 tick-lots = 1e14 micro
    CHECK(fee_micro(f, 1'000'000, 1'000'000, false) == 100'000'000'000'000LL);
}
