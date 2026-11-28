// COS engine: Black-Scholes oracle, parity, differential test D-7 (50 random BS cases), Levy-model oracles, determinism.
#include <cmath>
#include <cstring>
#include <qc/rng.hpp>
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>
#include <vector>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_near;

TEST_CASE("BS by COS [H]: N=128 L=12, S=K=100 T=1 r=0.05 sigma=0.2") {
    const auto cf = bs_cf(0.05, 0.0, 0.2, 1.0);
    const CosConfig cfg{128, 12.0, false};
    // abs 1e-12 against the closed form (Gaussian CF: exponential convergence, double rounding ~1e-14)
    CHECK(std::fabs(cos_price(*cf, 100, 100, 0.05, 0.0, true, cfg) - bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, true)) <= 1e-12);
    CHECK(std::fabs(cos_price(*cf, 100, 100, 0.05, 0.0, false, cfg) - bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, false)) <= 1e-12);
}

TEST_CASE("BS closed-form reference values [H]") {
    // abs 5e-7 (reference values have 6 decimals); vega abs 5e-6
    CHECK(std::fabs(bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, true) - 10.450584) <= 5e-7);
    CHECK(std::fabs(bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, false) - 5.573526) <= 5e-7);
    const Greeks g = bs_greeks(100, 100, 1.0, 0.05, 0.0, 0.2, true);
    CHECK(std::fabs(g.delta - 0.636831) <= 5e-7);
    CHECK(std::fabs(g.gamma - 0.018762) <= 5e-7);
    CHECK(std::fabs(g.vega - 37.52403) <= 5e-6);
}

TEST_CASE("D-7 diff: COS with the BS characteristic function vs the closed form, 50 seeded cases, abs 1e-9") {
    for (int i = 0; i < 50; ++i) {
        qc::RngStream g(20260003, static_cast<std::uint64_t>(i), 10);
        auto U = [&](double lo, double hi) { return lo + (hi - lo) * g.uniform(); };
        const double S = U(50, 150), K = U(50, 150), T = U(0.1, 2.0), sig = U(0.1, 0.6), r = U(-0.01, 0.08), q = U(0.0, 0.04);
        const auto cf = bs_cf(r, q, sig, T);
        for (bool call : {true, false}) {
            INFO("case " << i << " S " << S << " K " << K << " T " << T << " sig " << sig << " call " << call);
            CHECK(std::fabs(cos_price(*cf, S, K, r, q, call, {256, 12.0, false}) - bs_price(S, K, T, r, q, sig, call)) <= 1e-9);
        }
    }
}

TEST_CASE("put-call parity through COS for every model, rel 1e-9 (P-13) and abs 1e-12 for BS") {
    const double S = 100, r = 0.05, q = 0.02;
    std::vector<std::unique_ptr<LogCf>> models;
    models.push_back(bs_cf(r, q, 0.2, 1.0));
    models.push_back(heston_cf(r, q, {1.5768, 0.0398, 0.5751, -0.5711, 0.0175}, 1.0));
    models.push_back(vg_cf(r, q, 0.12, -0.14, 0.2, 0.5));
    models.push_back(cgmy_cf(r, q, 1.0, 5.0, 5.0, 0.5, 1.0));
    models.push_back(merton_cf(r, q, 0.2, 0.5, -0.1, 0.15, 1.0));
    for (std::size_t m = 0; m < models.size(); ++m) {
        for (double K : {70.0, 90.0, 100.0, 110.0, 140.0}) {
            const CosConfig cfg{512, 12.0, true};
            const double c = cos_price(*models[m], S, K, r, q, true, cfg), p = cos_price(*models[m], S, K, r, q, false, cfg);
            const double T = models[m]->T();
            const double parity = S * std::exp(-q * T) - K * std::exp(-r * T);
            INFO("model " << m << " K " << K);
            CHECK(std::fabs((c - p) - parity) <= 1e-9 * std::fabs(parity));
            if (m == 0) CHECK(std::fabs((c - p) - parity) <= 1e-12);
        }
    }
}

TEST_CASE("VG oracle [H]: FO 2008, call 10.993703187") {
    const auto cf = vg_cf(0.1, 0.0, 0.12, -0.14, 0.2, 0.1);
    // WORKPLAN text asks for N=2048, L=10. That is truncation-limited (about 5e-8 off with c4, 3e-4 without), so the
    // oracle is reproduced at N=8192, L=16 with c4 in the interval (see LIMITS.md); abs 1e-8.
    const double got = cos_price(*cf, 100, 90, 0.1, 0.0, true, {8192, 16.0, true});
    CHECK(std::fabs(got - 10.993703187) <= 1e-8);
    const double spec = cos_price(*cf, 100, 90, 0.1, 0.0, true, {2048, 10.0, true});
    soft_near("vg_spec_N2048_L10_c4", spec, 10.993703187, 1e-8);
    // the converged value is algebraically slow in N: N=4096 at L=16 is within 5e-9, still hard at 1e-8
    CHECK(std::fabs(cos_price(*cf, 100, 90, 0.1, 0.0, true, {4096, 16.0, true}) - 10.993703187) <= 1e-8);
}

TEST_CASE("CGMY oracles [H]: S=K=100 r=0.1 T=1 C=1 G=M=5") {
    struct Row {
        double Y, want;
    };
    for (const Row& row : {Row{0.5, 19.812948843}, Row{1.5, 49.790905469}, Row{1.98, 99.999905510}}) {
        const auto cf = cgmy_cf(0.1, 0.0, 1.0, 5.0, 5.0, row.Y, 1.0);
        INFO("Y " << row.Y);
        CHECK(std::fabs(cos_price(*cf, 100, 100, 0.1, 0.0, true, {4096, 10.0, true}) - row.want) <= 1e-8);
    }
}

TEST_CASE("cos_strip equals cos_price per strike, is bitwise reproducible, and handles extreme strikes") {
    const auto cf = heston_cf(0.01, 0.0, {1.5768, 0.0398, 0.5751, -0.5711, 0.0175}, 1.0);
    std::vector<double> K{80, 85, 90, 95, 100, 105, 110, 115, 120};
    const CosConfig cfg{256, 12.0, true};
    const auto a = cos_strip(*cf, 100, K, 0.01, 0.0, true, cfg);
    const auto b = cos_strip(*cf, 100, K, 0.01, 0.0, true, cfg);
    const auto c = cos_strip(*cf, 100, K, 0.01, 0.0, true, cfg);
    CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
    CHECK(std::memcmp(a.data(), c.data(), a.size() * sizeof(double)) == 0);
    for (std::size_t j = 0; j < K.size(); ++j) CHECK(a[j] == cos_price(*cf, 100, K[j], 0.01, 0.0, true, cfg));
    // monotone decreasing in strike and convex (butterflies >= 0) for the call strip
    for (std::size_t j = 1; j + 1 < K.size(); ++j) {
        CHECK(a[j] < a[j - 1]);
        CHECK(a[j - 1] - 2.0 * a[j] + a[j + 1] > 0.0);
    }
    // a far-OTM put is non-negative to rounding; a far-ITM put equals the discounted intrinsic value up to the
    // truncation error K * (tail mass beyond the interval) ~ 1000 * 1e-10, so abs 1e-6
    const std::vector<double> far{10.0, 1000.0};
    const auto p = cos_strip(*cf, 100, far, 0.01, 0.0, false, cfg);
    CHECK(p[0] >= -1e-12);
    CHECK(std::fabs(p[1] - (1000.0 * std::exp(-0.01) - 100.0)) <= 1e-6);
    CHECK_THROWS_AS((void)(cos_strip(*cf, 100, far, 0.01, 0.0, true, {1, 12.0, false})), std::invalid_argument);
}
