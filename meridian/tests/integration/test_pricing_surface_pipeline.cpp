// I-5: Heston (FO parameters) -> COS on 5 maturities x 15 strikes -> implied vol -> SSVI fit -> arbitrage checks ->
// Dupire local vol -> local-vol Monte Carlo (4 threads) re-pricing the surface it was built from. S = 1, r = q = 0.
#include <unistd.h>

#include <cmath>

#include "itest.hpp"
#include "meridian/pricing/arbitrage.hpp"
#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/local_vol.hpp"
#include "meridian/pricing/ssvi.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::pricing;

TEST_CASE("I-5: pricing surface pipeline") {
    const HestonParams hp{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
    std::vector<double> T, theta;
    std::vector<SsviQuote> quotes;
    std::vector<std::vector<double>> ks, ivs;
    double worst_roundtrip = 0.0;
    core::StateHasher h;
    for (int j = 0; j < 5; ++j) {
        const double t = 0.25 * (j + 1);
        const auto cf = heston_cf(0.0, 0.0, hp, t);
        std::vector<double> k(15), iv(15);
        for (int i = 0; i < 15; ++i) {
            k[i] = (-0.25 + 0.5 * i / 14.0) * std::sqrt(t);
            const double K = std::exp(k[i]);
            const bool call = K >= 1.0;  // out-of-the-money side: the time value carries all the digits
            const double price = cos_price(*cf, 1.0, K, 0.0, 0.0, call, {1024, 12.0, true});
            const auto v = implied_vol(price, 1.0, K, t, 0.0, 0.0, call);
            REQUIRE(v.has_value());
            iv[i] = *v;
            worst_roundtrip = std::fmax(worst_roundtrip, std::fabs(bs_price(1.0, K, t, 0.0, 0.0, *v, call) - price) / price);
        }
        const double atm_price = cos_price(*cf, 1.0, 1.0, 0.0, 0.0, true, {1024, 12.0, true});
        const auto atm = implied_vol(atm_price, 1.0, 1.0, t, 0.0, 0.0, true);
        REQUIRE(atm.has_value());
        T.push_back(t), theta.push_back(*atm * *atm * t), ks.push_back(k), ivs.push_back(iv);
        for (int i = 0; i < 15; ++i) quotes.push_back({theta.back(), k[i], iv[i] * iv[i] * t});
    }
    MESSAGE("worst IV round trip, relative price error " << worst_roundtrip);
    CHECK(worst_roundtrip <= 1e-10);  // TESTPLAN I-5

    const SsviFit fit = ssvi_calibrate(quotes);
    double se = 0.0;
    std::vector<SviRaw> slices;
    for (int j = 0; j < 5; ++j) {
        slices.push_back(ssvi_to_raw(fit.params, theta[j]));
        for (int i = 0; i < 15; ++i) {
            const double d = std::sqrt(ssvi_w(fit.params, theta[j], ks[j][i]) / T[j]) - ivs[j][i];
            se += d * d;
        }
        h.f64(theta[j]);
    }
    const double rmse = std::sqrt(se / 75.0);
    MESSAGE("SSVI rho " << fit.params.rho << " eta " << fit.params.eta << " gamma " << fit.params.gamma << " vol RMSE " << rmse);
    CHECK(rmse <= 5e-3);  // hard band; the 1e-3 target is soft
    meridian::testing::soft_in("soft_I5_ssvi_vol_rmse", rmse, 0.0, 1e-3);
    const auto rep = check_ssvi(fit.params, theta, -1.0, 1.0, 801);
    CHECK(rep.butterfly_ok);
    CHECK(rep.calendar_ok);

    const TotalVarianceSurface surf(T, slices);
    for (const int j : {1, 3}) {
        const std::vector<double> K{0.9, 1.0, 1.1};
        const auto mc = local_vol_mc_strip(surf, 1.0, K, T[j], 0.0, 0.0, true, 100'000, 100, 5, 4);
        for (std::size_t i = 0; i < K.size(); ++i) {
            const double iv = std::sqrt(surf.w(std::log(K[i]), T[j]) / T[j]);
            const double want = bs_price(1.0, K[i], T[j], 0.0, 0.0, iv, true);
            MESSAGE("LV-MC T " << T[j] << " K " << K[i] << " diff " << mc[i].price - want << " se " << mc[i].se);
            CHECK(std::fabs(mc[i].price - want) <= 4.0 * mc[i].se + 2e-3);  // the WP-15 band
            h.f64(mc[i].price);
        }
    }
    h.f64(fit.params.rho), h.f64(fit.params.eta), h.f64(fit.params.gamma);
    itest::write_digests("I-5", {{"surface", h.digest()}});
}
