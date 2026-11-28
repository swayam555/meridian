// Crank-Nicolson PDE, European options: closed-form value, order of convergence, spot interpolation, bad inputs.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <stdexcept>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/pde.hpp"

using namespace meridian::pricing;

namespace {
double euro(int nS, int nT) { return pde_price_1d(100, 100, 1.0, 0.05, 0.0, 0.2, false, false, {nS, nT, 4.0, 2}); }
}  // namespace

TEST_CASE("PDE European put S=K=100: 400 x 200 within 1e-3 of Black-Scholes [H]") {
    const double exact = bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, false);
    CHECK(std::fabs(exact - 5.573526) <= 1e-6);  // closed form [H]
    const double got = euro(400, 200);
    MESSAGE("PDE 400x200 = " << got << ", exact " << exact << ", error " << got - exact);
    CHECK(std::fabs(got - exact) <= 1e-3);
    meridian::testing::soft_near("pde_euro_400x200_research_1e-6", got, exact, 1e-6);  // [S]: research claim, not asserted
}

TEST_CASE("PDE European put: second-order convergence, error ratios in [3, 5] [H]") {
    const double exact = bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, false);
    const double e1 = std::fabs(euro(100, 50) - exact), e2 = std::fabs(euro(200, 100) - exact);
    const double e3 = std::fabs(euro(400, 200) - exact);
    MESSAGE("errors " << e1 << " " << e2 << " " << e3 << ", ratios " << e1 / e2 << " " << e2 / e3);
    CHECK(e1 / e2 >= 3.0);
    CHECK(e1 / e2 <= 5.0);
    CHECK(e2 / e3 >= 3.0);
    CHECK(e2 / e3 <= 5.0);
}

TEST_CASE("PDE European calls and puts away from the money and with a dividend yield [H: closed form]") {
    for (double S : {80.0, 93.7, 100.0, 117.3}) {
        for (bool call : {true, false}) {
            const double got = pde_price_1d(S, 100, 0.75, 0.03, 0.05, 0.3, call, false, {800, 400, 4.0, 2});
            const double want = bs_price(S, 100, 0.75, 0.03, 0.05, 0.3, call);
            CHECK(std::fabs(got - want) <= 1e-3);
        }
    }
    // long maturity, high volatility: the grid widens with sigma sqrt(T)
    const double got = pde_price_1d(100, 100, 5.0, 0.04, 0.0, 0.6, true, false, {1600, 800, 4.0, 2});
    CHECK(std::fabs(got - bs_price(100, 100, 5.0, 0.04, 0.0, 0.6, true)) <= 2e-3);
}

TEST_CASE("pde_price_1d rejects bad inputs") {
    CHECK_THROWS_AS((void)pde_price_1d(0, 100, 1, 0, 0, 0.2, true, false), std::invalid_argument);
    CHECK_THROWS_AS((void)pde_price_1d(100, 100, 1, 0, 0, 0.0, true, false), std::invalid_argument);
    CHECK_THROWS_AS((void)pde_price_1d(100, 100, 1, 0, 0, 0.2, true, false, {4, 10, 4.0, 2}), std::invalid_argument);
}
