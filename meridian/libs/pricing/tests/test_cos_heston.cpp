// Heston by COS: FO oracle, convergence table, sigma -> 0 limit.
#include <cmath>
#include <cstdio>
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_near;
using meridian::testing::soft_true;

namespace {
const HestonParams kFo{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
}

TEST_CASE("Heston COS oracle [H]: FO parameters S=K=100, N=500 L=12 -> 5.785155434") {
    const auto cf = heston_cf(0, 0, kFo, 1.0);
    // Interval with c4 (FO eq. 49): L=12 gives 5.78515543395. Without c4 the same L is truncation-limited to
    // 5.7851160 (4e-5 low); see LIMITS.md. abs 1e-8: the converged value was checked to 1e-9 by two methods.
    CHECK(std::fabs(cos_price(*cf, 100, 100, 0, 0, true, {500, 12.0, true}) - 5.785155434) <= 1e-8);
    CHECK(std::fabs(cos_price(*cf, 100, 100, 0, 0, true, {1000, 12.0, true}) - 5.785155434) <= 1e-8);
    // The often-quoted figure 5.785155450 is 1.6e-8 off: it is deliberately not asserted anywhere.
    soft_near("heston_cos_no_c4_L12", cos_price(*cf, 100, 100, 0, 0, true, {500, 12.0, false}), 5.785155434, 1e-8);
}

TEST_CASE("Heston COS convergence table [S]") {
    const auto cf = heston_cf(0, 0, kFo, 1.0);
    const double ref = 5.785155434;
    double prev = 1e9;
    bool mono = true;
    std::printf("Heston COS convergence (L=12, c4 in interval):\n  N        price        error\n");
    for (int N : {64, 96, 128, 160, 256, 500}) {
        const double v = cos_price(*cf, 100, 100, 0, 0, true, {N, 12.0, true});
        const double e = std::fabs(v - ref);
        std::printf("  %-4d  %.10f  %.3e\n", N, v, e);
        if (e > prev) mono = false;
        prev = e;
        if (N == 64) soft_near("heston_N64_approx_5.77236", v, 5.77236, 1e-3);
        if (N == 160) {
            soft_near("heston_N160_approx_5.7851329", v, 5.7851329, 1e-4);
            soft_true("heston_error_N160_below_1e-4", e < 1e-4);
        }
    }
    soft_true("heston_error_nonincreasing", mono);
    // hard backstop (5x wider than the soft claim): a gross bug would put N=160 off by cents
    CHECK(std::fabs(cos_price(*cf, 100, 100, 0, 0, true, {160, 12.0, true}) - ref) <= 5e-4);
}

TEST_CASE("Heston sigma -> 0 reduces to Black-Scholes with the mean integrated variance") {
    const double k = 2.0, th = 0.05, v0 = 0.03, T = 1.5;
    const double vbar = th * T + (v0 - th) * (1.0 - std::exp(-k * T)) / k;
    const double sig = std::sqrt(vbar / T);
    // sigma < 1e-6 takes the deterministic-variance branch of the CF: abs 1e-10 vs the BS closed form
    const auto cf0 = heston_cf(0.02, 0.01, {k, th, 1e-8, -0.5, v0}, T);
    for (double K : {80.0, 100.0, 125.0}) {
        CHECK(std::fabs(cos_price(*cf0, 100, K, 0.02, 0.01, true, {256, 12.0, false}) - bs_price(100, K, T, 0.02, 0.01, sig, true)) <= 1e-10);
    }
    // small but positive vol of vol: within the O(sigma^2) neighbourhood (soft band)
    const auto cf1 = heston_cf(0.02, 0.01, {k, th, 1e-3, -0.5, v0}, T);
    soft_near("heston_small_sigma_vs_bs", cos_price(*cf1, 100, 100, 0.02, 0.01, true, {256, 12.0, false}),
              bs_price(100, 100, T, 0.02, 0.01, sig, true), 1e-3);
}

TEST_CASE("Heston rho = 0 gives a symmetric smile in log-moneyness (put-call duality of equal-delta strikes)") {
    // With r = q = 0 and rho = 0 the law of ln(S_T/S_0) is symmetric under k -> -k after the measure change, so
    // C(K)/K = P(K')/S with K K' = S^2 (change of numeraire to the share measure maps Y to -Y).
    const auto cf = heston_cf(0, 0, {1.2, 0.04, 0.6, 0.0, 0.03}, 1.0);
    for (double K : {85.0, 95.0, 105.0}) {
        const double Kp = 10000.0 / K;
        const double c = cos_price(*cf, 100, K, 0, 0, true, {800, 14.0, true});
        const double p = cos_price(*cf, 100, Kp, 0, 0, false, {800, 14.0, true});
        CHECK(std::fabs(c / K - p / 100.0) <= 1e-8);  // abs 1e-8: two truncation errors of ~1e-10 each
    }
}
