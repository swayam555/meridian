// Arbitrage diagnostics: slice butterfly, surface calendar, calibrated slice is arbitrage-free (P-15).
#include <cmath>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/arbitrage.hpp"

using namespace meridian::pricing;

namespace {
const SviRaw kVogt{-0.0410, 0.1331, 0.3060, 0.3586, 0.4153};
const SviRaw kFree{0.04, 0.4, -0.4, 0.0, 0.1};
}  // namespace

TEST_CASE("check_svi_slice flags Vogt's slice and passes an arbitrage-free one") {
    const auto bad = check_svi_slice(kVogt, -1.5, 1.5, 3001);
    CHECK_FALSE(bad.butterfly_ok);
    CHECK(bad.min_g < -0.03);  // independent minimum -0.0328636 (mpmath), grid step 1e-3
    CHECK(bad.min_g >= -0.0328636);
    CHECK_FALSE(bad.bad_points.empty());
    for (const auto& [k, g] : bad.bad_points) {
        CHECK(g < 0.0);
        CHECK(std::fabs(k - 0.88) < 0.9);  // the violating region is around k ~ 0.9, not in the left wing
    }
    const auto ok = check_svi_slice(kFree, -5.0, 5.0, 2001);
    CHECK(ok.butterfly_ok);
    CHECK(ok.bad_points.empty());
    CHECK(ok.min_g > 0.08);
    CHECK(ok.calendar_ok);
    CHECK_THROWS((void)check_svi_slice(kFree, 1.0, 1.0, 10));
    CHECK_THROWS((void)check_svi_slice(kFree, -1.0, 1.0, 1));
}

TEST_CASE("check_surface: calendar spreads") {
    SviRaw s2 = kFree;
    s2.a += 0.01;  // a parallel upward shift of w: later slice dominates
    const auto ok = check_surface({0.5, 1.0}, {kFree, s2}, -2.0, 2.0, 801);
    CHECK(ok.calendar_ok);
    CHECK(ok.butterfly_ok);
    const auto swapped = check_surface({0.5, 1.0}, {s2, kFree}, -2.0, 2.0, 801);
    CHECK_FALSE(swapped.calendar_ok);
    CHECK(std::fabs(swapped.max_calendar_violation - 0.01) <= 1e-12);  // exactly the shift
    CHECK_THROWS((void)check_surface({1.0, 0.5}, {kFree, s2}, -1.0, 1.0, 11));
    CHECK_THROWS((void)check_surface({1.0}, {kFree, s2}, -1.0, 1.0, 11));
}
