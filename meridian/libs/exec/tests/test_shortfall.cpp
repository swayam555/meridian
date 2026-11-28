// Implementation shortfall: components sum exactly to the total on hand cases (integers in tick-lots).
#include <qc/test.hpp>

#include <algorithm>
#include <vector>

#include "meridian/exec/shortfall.hpp"

using namespace meridian;
using namespace meridian::exec;
using meridian::backtest::FillReport;

namespace {
FillReport fill(Px px, Qty q, Cash fee = 0) {
    FillReport f;
    f.px = px, f.qty = q, f.fee = fee;
    return f;
}
}  // namespace

TEST_CASE("IS [H]: buy, partial fill, hand-computed") {
    // decision 100, arrival 102, fills 3 @ 103 and 2 @ 104, end 106, target 8, fees 0.5 tick-lots
    const std::vector<FillReport> fills = {fill(103, 3, 200'000), fill(104, 2, 300'000)};
    const IsBreakdown b = implementation_shortfall(Side::Buy, 100, 102, 106, 8, fills);
    CHECK(b.delay == 10.0);          // (102-100) * 5
    CHECK(b.impact_timing == 7.0);   // 3*(103-102) + 2*(104-102)
    CHECK(b.opportunity == 18.0);    // (106-100) * 3
    CHECK(b.fees == 0.5);
    CHECK(b.total == 35.5);
    // the paper-vs-actual definition, in integers: sum q px - Qe decision + (target - Qe)(end - decision)
    const double direct = (3 * 103 + 2 * 104) - 5 * 100 + 3 * (106 - 100);
    CHECK(b.delay + b.impact_timing + b.opportunity == direct);
    CHECK(b.total == direct + b.fees);
}

TEST_CASE("IS [H]: sell mirrors buy; full fill has no opportunity cost; no fill is all opportunity") {
    const IsBreakdown s = implementation_shortfall(Side::Sell, 100, 99, 95, 6, {fill(98, 4), fill(97, 2, -1'000'000)});
    CHECK(s.delay == 6.0);           // sell: -(99-100) * 6
    CHECK(s.impact_timing == 4.0 * 1 + 2.0 * 2);  // -(98-99)*4 - (97-99)*2
    CHECK(s.opportunity == 0.0);
    CHECK(s.fees == -1.0);
    CHECK(s.total == 6.0 + 8.0 + 0.0 - 1.0);
    const IsBreakdown none = implementation_shortfall(Side::Buy, 100, 101, 104, 10, {});
    CHECK(none.delay == 0.0);
    CHECK(none.impact_timing == 0.0);
    CHECK(none.opportunity == 40.0);
    CHECK(none.total == 40.0);
    // a favourable move is a negative cost
    CHECK(implementation_shortfall(Side::Buy, 100, 100, 96, 5, {}).total == -20.0);
    CHECK_THROWS_AS((void)implementation_shortfall(Side::Buy, 100, 100, 100, 1, {fill(100, 2)}), std::invalid_argument);
}

TEST_CASE("IS [H]: components sum to the total for 1000 integer cases") {
    for (int c = 0; c < 1000; ++c) {
        const Px dec = 1000 + c % 17, arr = dec + (c % 5) - 2, end = arr + (c % 11) - 5;
        const Qty target = 20 + c % 13;
        std::vector<FillReport> fills;
        Qty left = target - (c % 7);
        for (int i = 0; left > 0 && i < 4; ++i) {
            const Qty q = std::min<Qty>(left, 1 + (c + i) % 6);
            fills.push_back(fill(arr + (c * 7 + i) % 5 - 2, q, (c + i) * 1'000'000));
            left -= q;
        }
        for (Side side : {Side::Buy, Side::Sell}) {
            const IsBreakdown b = implementation_shortfall(side, dec, arr, end, target, fills);
            const double s = side == Side::Buy ? 1.0 : -1.0;
            double paper = 0.0, qe = 0.0, fee = 0.0;
            for (const FillReport& f : fills) paper += static_cast<double>(f.qty * f.px), qe += static_cast<double>(f.qty), fee += static_cast<double>(f.fee) / 1e6;
            const double direct = s * (paper - qe * dec + (target - qe) * (end - dec)) + fee;
            CHECK(b.total == direct);
            CHECK(b.total == ((b.delay + b.impact_timing) + b.opportunity) + b.fees);
        }
    }
}
