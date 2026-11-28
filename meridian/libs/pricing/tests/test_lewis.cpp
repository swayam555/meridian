// Lewis (2001) single-integral pricing against COS (independent method) and closed forms.
#include <cmath>
#include <cstdio>
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>
#include <vector>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/lewis.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_near;

namespace {
const HestonParams kFo{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
}

TEST_CASE("Lewis = COS [H]: Heston FO, 9 strikes 80..120, abs 1e-9") {
    const auto cf = heston_cf(0, 0, kFo, 1.0);
    std::vector<double> K;
    for (int i = 0; i < 9; ++i) K.push_back(80.0 + 5.0 * i);
    const auto cosv = cos_strip(*cf, 100, K, 0, 0, true, {500, 12.0, true});
    for (std::size_t j = 0; j < K.size(); ++j) {
        const double lw = lewis_price(*cf, 100, K[j], 0, 0, true);
        INFO("K " << K[j] << " lewis " << lw << " cos " << cosv[j]);
        CHECK(std::fabs(lw - cosv[j]) <= 1e-9);
        if (K[j] == 100.0) CHECK(std::fabs(lw - 5.785155434) <= 1e-8);
    }
}

TEST_CASE("Lewis vs closed form: BS calls and puts, abs 1e-10") {
    for (double sig : {0.1, 0.3, 0.6}) {
        for (double K : {70.0, 100.0, 140.0}) {
            const auto cf = bs_cf(0.03, 0.01, sig, 1.3);
            for (bool call : {true, false}) {
                INFO("sigma " << sig << " K " << K << " call " << call);
                CHECK(std::fabs(lewis_price(*cf, 100, K, 0.03, 0.01, call) - bs_price(100, K, 1.3, 0.03, 0.01, sig, call)) <= 1e-10);
            }
        }
    }
}

TEST_CASE("D-6 diff: COS (N=512) vs Lewis on Heston and Merton, rel 1e-7; Levy models are reported") {
    const auto hes = heston_cf(0.02, 0.01, kFo, 1.0);
    const auto mer = merton_cf(0.02, 0.01, 0.2, 0.5, -0.1, 0.15, 1.0);
    for (double K : {80.0, 90.0, 100.0, 110.0, 120.0}) {
        for (const LogCf* cf : {hes.get(), mer.get()}) {
            const double a = cos_price(*cf, 100, K, 0.02, 0.01, true, {512, 12.0, true});
            const double b = lewis_price(*cf, 100, K, 0.02, 0.01, true);
            INFO("K " << K << " cos " << a << " lewis " << b);
            CHECK(std::fabs(a - b) <= 1e-7 * std::fabs(a));
        }
    }
    // VG and CGMY: reported only (slow algebraic decay of the CF; VG is about 3e-7 off, see LIMITS)
    const auto vg = vg_cf(0.1, 0.0, 0.12, -0.14, 0.2, 0.1);
    const auto cg = cgmy_cf(0.1, 0.0, 1.0, 5.0, 5.0, 0.5, 1.0);
    const double vg_cos = cos_price(*vg, 100, 90, 0.1, 0.0, true, {8192, 16.0, true});
    const double vg_lw = lewis_price(*vg, 100, 90, 0.1, 0.0, true);
    const double cg_cos = cos_price(*cg, 100, 100, 0.1, 0.0, true, {4096, 10.0, true});
    const double cg_lw = lewis_price(*cg, 100, 100, 0.1, 0.0, true);
    std::printf("Lewis vs COS: VG %.10f vs %.10f (diff %.2e); CGMY Y=0.5 %.10f vs %.10f (diff %.2e)\n", vg_lw, vg_cos,
                vg_lw - vg_cos, cg_lw, cg_cos, cg_lw - cg_cos);
    soft_near("lewis_vg_vs_cos", vg_lw, vg_cos, 5e-6);
    soft_near("lewis_cgmy05_vs_cos", cg_lw, cg_cos, 1e-6);
}

TEST_CASE("Lewis put-call parity and argument checks") {
    const auto cf = heston_cf(0.02, 0.01, kFo, 0.5);
    const double c = lewis_price(*cf, 100, 105, 0.02, 0.01, true), p = lewis_price(*cf, 100, 105, 0.02, 0.01, false);
    CHECK(std::fabs((c - p) - (100.0 * std::exp(-0.005) - 105.0 * std::exp(-0.01))) <= 1e-12);
    CHECK_THROWS_AS((void)(lewis_price(*cf, -1, 100, 0, 0, true)), std::invalid_argument);
}
