// Bermudan max-call on 2 assets (Andersen-Broadie setup): r = 0.05, q = 0.1, sigma = 0.2, rho = 0, T = 3, 9 dates.
// Reference values and the (corrected) AB 95% intervals are those of research/02 section 4.2.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <string>

#include "meridian/pricing/lsm.hpp"

using namespace meridian::pricing;

TEST_CASE("LSM Bermudan max-call: inside [AB_lo - 3 se - 0.03, AB_hi + 3 se] [H band]") {
    struct Row {
        double S0, ref, lo, hi;
    };
    for (const Row& row : {Row{90, 8.075, 8.053, 8.082}, Row{100, 13.902, 13.892, 13.934},
                           Row{110, 21.345, 21.316, 21.359}}) {
        const double S0[2] = {row.S0, row.S0};
        const auto got = lsm_bermudan_max_call(S0, 100, 3.0, 0.05, 0.1, 0.2, 0.0, 9, {100000, 9, 3, true, 1, 4, true});
        MESSAGE("S0 " << row.S0 << ": LSM " << got.price << " se " << got.se << " ref " << row.ref << " AB [" << row.lo
                      << ", " << row.hi << "]");
        CHECK(got.price >= row.lo - 3.0 * got.se - 0.03);
        CHECK(got.price <= row.hi + 3.0 * got.se);
        meridian::testing::soft_in("bermudan_in_AB_S" + std::to_string(static_cast<int>(row.S0)), got.price, row.lo,
                                   row.hi);
    }
}
