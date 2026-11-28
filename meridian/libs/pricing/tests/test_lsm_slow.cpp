// LSM against the independently computed American put grid (research/02 section 4.1): K = 40, r = 0.06, q = 0,
// 50 exercise dates per year, 1e5 regression + 1e5 pricing paths. LS 2001's printed columns are NOT used.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <string>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/lsm.hpp"

using namespace meridian::pricing;

namespace {
struct Row {
    double S, sigma, T, american, european;
};
constexpr Row kRows[] = {
    {36, 0.2, 1, 4.487, 3.844}, {36, 0.2, 2, 4.848, 3.763}, {36, 0.4, 1, 7.109, 6.711}, {36, 0.4, 2, 8.514, 7.700},
    {38, 0.2, 1, 3.257, 2.852}, {38, 0.2, 2, 3.751, 2.991}, {38, 0.4, 1, 6.155, 5.834}, {38, 0.4, 2, 7.675, 6.979},
    {40, 0.2, 1, 2.320, 2.066}, {40, 0.2, 2, 2.890, 2.356}, {40, 0.4, 1, 5.318, 5.060}, {40, 0.4, 2, 6.923, 6.326},
    {42, 0.2, 1, 1.621, 1.465}, {42, 0.2, 2, 2.217, 1.841}, {42, 0.4, 1, 4.588, 4.379}, {42, 0.4, 2, 6.250, 5.736},
    {44, 0.2, 1, 1.113, 1.017}, {44, 0.2, 2, 1.693, 1.429}, {44, 0.4, 1, 3.953, 3.783}, {44, 0.4, 2, 5.647, 5.202}};
}  // namespace

TEST_CASE("LSM American put grid: within 3 se + 0.02 of the finite-difference values [H]") {
    for (const Row& row : kRows) {
        CHECK(std::fabs(bs_price(row.S, 40, row.T, 0.06, 0.0, row.sigma, false) - row.european) <= 1e-3);
        const LsmConfig cfg{100000, static_cast<int>(50 * row.T), 3, true, 1, 4, true};
        const auto got = lsm_american_put(row.S, 40, row.T, 0.06, 0.0, row.sigma, cfg);
        MESSAGE("S " << row.S << " sigma " << row.sigma << " T " << row.T << ": LSM " << got.price << " se " << got.se
                     << " ref " << row.american << " diff " << got.price - row.american);
        CHECK(std::fabs(got.price - row.american) <= 3.0 * got.se + 0.02);
        const std::string name = "lsm_put_2se_S" + std::to_string(static_cast<int>(row.S)) + "_v" +
                                 std::to_string(static_cast<int>(100 * row.sigma)) + "_T" +
                                 std::to_string(static_cast<int>(row.T));
        meridian::testing::soft_near(name, got.price, row.american, 2.0 * got.se);
    }
}
