// Full-size rough Heston checks: the Heston reference price through alpha = 1, step convergence for alpha < 1 and the
// short-maturity ATM skew (qualitative).
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <string>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/rough_heston.hpp"

using namespace meridian::pricing;

namespace {
const RoughHestonParams kRough{0.62, 0.1, 0.3156, 0.331, -0.681, 0.0392};
const CosConfig kCos{256, 12.0, true};
}  // namespace

TEST_CASE("alpha = 1 at 2000 steps reproduces the converged Heston price 5.785155434 [H]") {
    const RoughHestonParams p{1.0, 1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
    const auto cf = rough_heston_cf(0.0, 0.0, p, 1.0, 2000);
    const double got = cos_price(*cf, 100, 100, 0, 0, true, {500, 12.0, true});
    MESSAGE("price " << got << " diff " << got - 5.785155434);
    CHECK(std::fabs(got - 5.785155434) <= 1e-6);
}

TEST_CASE("alpha < 1: prices converge in the number of Adams steps and in the COS settings") {
    for (double T : {1.0 / 52.0, 0.5, 2.0}) {
        double price[4];
        int i = 0;
        for (int n : {200, 400, 800, 1600}) {
            price[i++] = cos_price(*rough_heston_cf(0, 0, kRough, T, n), 100, 100, 0, 0, true, kCos);
        }
        const double d1 = std::fabs(price[1] - price[0]), d2 = std::fabs(price[2] - price[1]);
        const double d3 = std::fabs(price[3] - price[2]);
        MESSAGE("T " << T << " price(1600) " << price[3] << " diffs " << d1 << " " << d2 << " " << d3);
        CHECK(d2 < d1);
        CHECK(d3 < d2);
        meridian::testing::soft_in("rough_adams_diff_ratio_T" + std::to_string(T), d2 / d3, 2.0, 5.0);
        const double wide = cos_price(*rough_heston_cf(0, 0, kRough, T, 400), 100, 100, 0, 0, true, {384, 14.0, true});
        CHECK(std::fabs(wide - price[1]) <= 1e-5);
    }
}

TEST_CASE("short-maturity ATM skew steepens like a power law (qualitative)") {
    double skew[2];
    int i = 0;
    for (double T : {1.0 / 52.0, 0.5}) {
        const auto cf = rough_heston_cf(0, 0, kRough, T, 400);
        const double h = 0.02 * std::sqrt(T);
        const double Ku = 100 * std::exp(h), Kd = 100 * std::exp(-h);
        const auto up = implied_vol(cos_price(*cf, 100, Ku, 0, 0, true, kCos), 100, Ku, T, 0, 0, true);
        const auto dn = implied_vol(cos_price(*cf, 100, Kd, 0, 0, true, kCos), 100, Kd, T, 0, 0, true);
        REQUIRE(up.has_value());
        REQUIRE(dn.has_value());
        skew[i++] = (*up - *dn) / (2.0 * h);
    }
    const double exponent = std::log(skew[0] / skew[1]) / std::log((1.0 / 52.0) / 0.5);
    MESSAGE("ATM skew " << skew[0] << " (1w) " << skew[1] << " (6m), exponent " << exponent << " vs H - 1/2 = -0.38");
    CHECK(skew[0] < skew[1]);  // negative skew, steeper at the short end
    CHECK(skew[1] < 0.0);
    meridian::testing::soft_near("rough_skew_exponent", exponent, kRough.alpha - 1.0, 0.15);
}
