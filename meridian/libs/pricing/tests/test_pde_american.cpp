// Penalty-method American PDE: converged-tree value, McDonald-Schroder symmetry, early exercise premium.
#include <algorithm>
#include <cmath>
#include <qc/test.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/pde.hpp"
#include "meridian/pricing/tree.hpp"

using namespace meridian::pricing;

TEST_CASE("PDE American put S=K=100: 6.090 within 2e-3 at 800 x 400 [H]") {
    const double got = pde_price_1d(100, 100, 1.0, 0.05, 0.0, 0.2, false, true, {800, 400, 4.0, 2});
    const double crr = crr_price(100, 100, 1.0, 0.05, 0.0, 0.2, 8000, false, true);
    MESSAGE("PDE 800x400 = " << got << ", CRR n=8000 = " << crr);
    CHECK(std::fabs(got - 6.090) <= 2e-3);
    CHECK(std::fabs(got - crr) <= 2e-3);  // second implementation
}

TEST_CASE("McDonald-Schroder symmetry: C_am(S, K, r, q) = P_am(K, S, q, r) within 1e-3 [H]") {
    const double cases[][6] = {// S, K, T, r, q, sigma
                               {100, 110, 1.0, 0.06, 0.03, 0.25},
                               {100, 90, 0.5, 0.02, 0.07, 0.40},
                               {100, 100, 2.0, 0.05, 0.05, 0.20}};
    const PdeConfig cfg{800, 400, 4.0, 2};
    for (const auto& c : cases) {
        const double call = pde_price_1d(c[0], c[1], c[2], c[3], c[4], c[5], true, true, cfg);
        const double put = pde_price_1d(c[1], c[0], c[2], c[4], c[3], c[5], false, true, cfg);
        MESSAGE("call " << call << " mirrored put " << put << " diff " << call - put);
        CHECK(std::fabs(call - put) <= 1e-3);
    }
}

TEST_CASE("early exercise: American >= European, and the q = 0 American call equals the European call") {
    const PdeConfig cfg{400, 200, 4.0, 2};
    for (double S : {80.0, 100.0, 125.0}) {
        for (double q : {0.0, 0.08}) {
            for (bool call : {true, false}) {
                const double am = pde_price_1d(S, 100, 1.0, 0.05, q, 0.2, call, true, cfg);
                const double eu = pde_price_1d(S, 100, 1.0, 0.05, q, 0.2, call, false, cfg);
                CHECK(am >= eu);
                CHECK(am >= std::max(call ? S - 100 : 100 - S, 0.0) - 1e-6);
            }
        }
        const double am = pde_price_1d(S, 100, 1.0, 0.05, 0.0, 0.2, true, true, cfg);
        const double eu = pde_price_1d(S, 100, 1.0, 0.05, 0.0, 0.2, true, false, cfg);
        CHECK(std::fabs(am - eu) <= 1e-6);
    }
    // deep in the exercise region the put is worth its intrinsic value
    CHECK(std::fabs(pde_price_1d(50, 100, 1.0, 0.05, 0.0, 0.2, false, true, cfg) - 50.0) <= 1e-4);
}
