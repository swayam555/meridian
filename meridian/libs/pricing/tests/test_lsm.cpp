// Fast Longstaff-Schwartz checks: one exercise date is European, ordering against the PDE, immediate exercise, inputs.
#include <cmath>
#include <qc/test.hpp>
#include <stdexcept>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/lsm.hpp"
#include "meridian/pricing/pde.hpp"

using namespace meridian::pricing;

TEST_CASE("LSM with one exercise date is the European put [H: closed form, seeded]") {
    const double want = bs_price(40, 40, 1.0, 0.06, 0.0, 0.2, false);
    for (bool anti : {true, false}) {
        const auto got = lsm_american_put(40, 40, 1.0, 0.06, 0.0, 0.2, {40000, 1, 3, anti, 3, 2, true});
        MESSAGE("antithetic " << anti << ": " << got.price << " se " << got.se << " want " << want);
        CHECK(std::fabs(got.price - want) <= 4.0 * got.se);
        CHECK(got.se > 0.0);
    }
}

TEST_CASE("LSM American put lies between the European and the PDE American value (within noise)") {
    const double eu = bs_price(40, 40, 1.0, 0.06, 0.0, 0.2, false);
    const double am = pde_price_1d(40, 40, 1.0, 0.06, 0.0, 0.2, false, true);
    for (bool independent : {true, false}) {
        const auto got = lsm_american_put(40, 40, 1.0, 0.06, 0.0, 0.2, {20000, 25, 3, true, 1, 2, independent});
        CHECK(got.price > eu + 3.0 * got.se);
        CHECK(got.price < am + 3.0 * got.se);
    }
}

TEST_CASE("LSM exercises at t = 0 when the payoff beats continuing") {
    const auto got = lsm_american_put(20, 40, 1.0, 0.06, 0.0, 0.2, {4000, 20, 3, true, 1, 1, true});
    CHECK(got.price == 20.0);
    CHECK(got.se == 0.0);
}

TEST_CASE("Bermudan max-call with one date and corr = 1 is a European call [H]") {
    const double S0[2] = {100, 100};
    const auto got = lsm_bermudan_max_call(S0, 100, 1.0, 0.05, 0.1, 0.2, 1.0, 1, {40000, 50, 3, true, 5, 2, true});
    const double want = bs_price(100, 100, 1.0, 0.05, 0.1, 0.2, true);
    CHECK(std::fabs(got.price - want) <= 4.0 * got.se);
}

TEST_CASE("LSM rejects bad inputs") {
    const double S2[2] = {100, 100};
    const double S3[3] = {100, 100, 100};
    CHECK_THROWS_AS((void)lsm_american_put(40, 40, 1, 0.06, 0, 0.2, {1001, 10, 3, true, 1, 1, true}), std::invalid_argument);
    CHECK_THROWS_AS((void)lsm_american_put(40, 40, 1, 0.06, 0, 0.2, {1000, 10, 7, true, 1, 1, true}), std::invalid_argument);
    CHECK_THROWS_AS((void)lsm_american_put(40, 40, 0, 0.06, 0, 0.2, {1000, 10, 3, true, 1, 1, true}), std::invalid_argument);
    CHECK_THROWS_AS((void)lsm_bermudan_max_call(S3, 100, 1, 0.05, 0.1, 0.2, 0, 9), std::invalid_argument);
    CHECK_THROWS_AS((void)lsm_bermudan_max_call(S2, 100, 1, 0.05, 0.1, 0.2, 1.5, 9), std::invalid_argument);
}
