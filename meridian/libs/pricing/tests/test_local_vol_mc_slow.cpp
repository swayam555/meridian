// Dupire repricing: local-vol MC from an SSVI-derived surface reprices 5 strikes at 2 maturities.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/arbitrage.hpp"
#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/local_vol.hpp"
#include "meridian/pricing/ssvi.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_near;

TEST_CASE("slow: local-vol MC reprices an SSVI surface (rho -0.3, eta 1, gamma 0.5)") {
    const SsviParams p{-0.3, 1.0, 0.5};
    REQUIRE(ssvi_sufficient_no_arb(p));
    std::vector<double> T, theta;
    std::vector<SviRaw> slices;
    for (double t = 0.25; t <= 1.0 + 1e-9; t += 0.25) {
        T.push_back(t);
        theta.push_back(0.04 * t);  // 20% ATM vol
        slices.push_back(ssvi_to_raw(p, 0.04 * t));
    }
    const auto arb = check_surface(T, slices, -2.0, 2.0, 801);
    CHECK(arb.butterfly_ok);
    CHECK(arb.calendar_ok);
    const TotalVarianceSurface surf(T, slices);

    const double S = 1.0, r = 0.0, q = 0.0;
    const std::vector<double> mono = {0.85, 0.93, 1.0, 1.07, 1.15};
    for (double mat : {0.5, 1.0}) {
        std::vector<double> K;
        for (double m : mono) K.push_back(m);  // F = S since r = q = 0
        const auto mc = local_vol_mc_strip(surf, S, K, mat, r, q, true, 200000, 200, 20240601, 4);
        for (std::size_t i = 0; i < K.size(); ++i) {
            const double iv = std::sqrt(surf.w(std::log(K[i]), mat) / mat);
            const double target = bs_price(S, K[i], mat, r, q, iv, true);
            const double err = mc[i].price - target;
            MESSAGE("T " << mat << " K " << K[i] << ": MC " << mc[i].price << " target " << target << " err " << err << " se "
                         << mc[i].se << " (" << err / mc[i].se << " se)");
            // hard: within 4 MC se + 2e-3 discretisation band; the research figure 1e-5 is soft
            CHECK(std::fabs(err) <= 4.0 * mc[i].se + 2e-3);
            soft_near("soft_dupire_reprice_T" + std::to_string(mat) + "_K" + std::to_string(K[i]), mc[i].price, target, 1e-5);
        }
    }
}
