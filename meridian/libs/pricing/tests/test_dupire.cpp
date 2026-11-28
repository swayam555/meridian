// TotalVarianceSurface, Dupire local variance [H], local-vol MC determinism (parallel).
#include <cmath>
#include <cstring>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/local_vol.hpp"
#include "meridian/pricing/ssvi.hpp"

using namespace meridian::pricing;

namespace {
TotalVarianceSurface flat_surface(double sigma) {
    std::vector<double> T = {0.5, 1.0, 2.0};
    std::vector<SviRaw> s;
    for (double t : T) s.push_back({sigma * sigma * t, 0.0, 0.0, 0.0, 0.1});  // b = 0: w = a, flat in k
    return TotalVarianceSurface(T, s);
}
TotalVarianceSurface ssvi_surface() {
    const SsviParams p{-0.3, 1.0, 0.5};
    std::vector<double> T;
    std::vector<SviRaw> s;
    for (double t = 0.25; t <= 2.0 + 1e-9; t += 0.25) {
        T.push_back(t);
        s.push_back(ssvi_to_raw(p, 0.04 * t));  // ATM vol 20%
    }
    return TotalVarianceSurface(T, s);
}
bool same(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }
}  // namespace

TEST_CASE("Dupire [H]: a flat surface w = sigma^2 T has local variance sigma^2 everywhere") {
    const double sigma = 0.27;
    const auto s = flat_surface(sigma);
    for (double T : {0.05, 0.3, 0.5, 0.8, 1.0, 1.7, 2.0}) {
        for (double k : {-2.0, -0.5, 0.0, 0.3, 1.5}) {
            CHECK(std::fabs(dupire_local_var(s, k, T) - sigma * sigma) <= 1e-12);  // exact algebra, rounding only
        }
    }
}

TEST_CASE("TotalVarianceSurface: linear in T, derivatives, scaling before the first slice") {
    const auto s = ssvi_surface();
    // between slices: w is the exact blend of the neighbours and dw/dT the slope
    const double k = 0.2;
    const double w1 = s.w(k, 0.5), w2 = s.w(k, 0.75);
    CHECK(std::fabs(s.w(k, 0.625) - 0.5 * (w1 + w2)) <= 1e-15);
    CHECK(std::fabs(s.dw_dT(k, 0.6) - (w2 - w1) / 0.25) <= 1e-13);
    CHECK(std::fabs(s.dw_dT(k, 0.7) - s.dw_dT(k, 0.55)) <= 1e-15);  // constant inside a segment
    // before the first slice: w = w0 T / T0
    CHECK(std::fabs(s.w(k, 0.1) - s.w(k, 0.25) * 0.4) <= 1e-15);
    CHECK(std::fabs(s.dw_dT(k, 0.1) - s.w(k, 0.25) / 0.25) <= 1e-14);
    // k derivatives vs central differences
    const double h = 1e-5;
    CHECK(std::fabs((s.w(k + h, 0.9) - s.w(k - h, 0.9)) / (2 * h) - s.dw_dk(k, 0.9)) <= 1e-9);
    CHECK(std::fabs((s.dw_dk(k + h, 0.9) - s.dw_dk(k - h, 0.9)) / (2 * h) - s.d2w_dk2(k, 0.9)) <= 1e-9);
    CHECK_THROWS(TotalVarianceSurface({1.0, 0.5}, {SviRaw{0.1, 0, 0, 0, 0.1}, SviRaw{0.1, 0, 0, 0, 0.1}}));
    CHECK_THROWS(TotalVarianceSurface({}, {}));
    CHECK_THROWS(TotalVarianceSurface({1.0}, {}));
}

TEST_CASE("Dupire local variance equals the price form dC/dT / (K^2 C_KK / 2) [H, independent]") {
    // r = q = 0, F = 1, K = e^k: C(K,T) = BS(F=1, K, sqrt(w(ln K, T))); sigma_loc^2 = C_T / (K^2 C_KK / 2).
    const auto s = ssvi_surface();
    auto C = [&](double K, double T) {
        return bs_price(OptType::Call, 1.0, K, std::sqrt(s.w(std::log(K), T)));
    };
    for (double T : {0.4, 0.625, 1.3}) {  // inside segments (the T difference must not straddle a node)
        for (double k : {-0.4, -0.1, 0.0, 0.15, 0.4}) {
            const double K = std::exp(k), hK = 1e-3 * K, hT = 1e-4;
            const double CT = (C(K, T + hT) - C(K, T - hT)) / (2 * hT);
            const double CKK = (C(K + hK, T) - 2 * C(K, T) + C(K - hK, T)) / (hK * hK);
            const double fd = CT / (0.5 * K * K * CKK);
            const double lv = dupire_local_var(s, k, T);
            // rel 1e-4: central differences with h = 1e-3 K carry O(h^2) ~ 1e-6 plus rounding 1e-16 / h^2 ~ 1e-10 in C_KK
            CHECK(std::fabs(lv - fd) <= 1e-4 * lv);
        }
    }
}

TEST_CASE("Dupire returns NaN where the slice has butterfly arbitrage (g <= 0)") {
    const TotalVarianceSurface s({0.99}, {SviRaw{-0.0410, 0.1331, 0.3060, 0.3586, 0.4153}});
    // the Dupire denominator IS Durrleman's g, so it is negative at Vogt's minimum (g = -0.0329 at k = 0.879)
    CHECK(std::isnan(dupire_local_var(s, 0.8792625416, 0.99)));
    CHECK(std::isfinite(dupire_local_var(s, 0.0, 0.5)));
    CHECK_THROWS((void)dupire_local_var(s, 0.0, 0.0));
}

TEST_CASE("local-vol MC is bitwise identical for threads 1, 4, 16 [parallel]") {
    const auto s = ssvi_surface();
    const std::vector<double> K = {0.9, 1.0, 1.1};
    const auto ref = local_vol_mc_strip(s, 1.0, K, 1.0, 0.02, 0.01, true, 5000, 20, 99, 1);  // 5 blocks, last one partial
    CHECK(ref.size() == 3);
    for (unsigned t : {4u, 16u}) {
        const auto r = local_vol_mc_strip(s, 1.0, K, 1.0, 0.02, 0.01, true, 5000, 20, 99, t);
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(same(r[i].price, ref[i].price));
            CHECK(same(r[i].se, ref[i].se));
        }
    }
    double se1 = 0, se2 = 0;
    const double p1 = local_vol_mc_price(s, 1.0, 1.0, 1.0, 0.02, 0.01, true, 5000, 20, 99, 4, &se1);
    CHECK(same(p1, ref[1].price));
    const double p2 = local_vol_mc_price(s, 1.0, 1.0, 1.0, 0.02, 0.01, true, 5000, 20, 100, 4, &se2);
    CHECK_FALSE(same(p1, p2));  // a different seed changes the answer
    CHECK(se1 > 0.0);
    CHECK_THROWS((void)local_vol_mc_price(s, 1.0, 1.0, 1.0, 0.0, 0.0, true, 0, 20, 1, 1));
}

TEST_CASE("local-vol MC of a flat surface matches Black-Scholes within 4 se [stat]") {
    const auto s = flat_surface(0.2);
    for (bool call : {true, false}) {
        double se = 0;
        const double p = local_vol_mc_price(s, 100.0, 105.0, 1.0, 0.03, 0.01, call, 40000, 10, 5, 4, &se);
        const double ref = bs_price(100.0, 105.0, 1.0, 0.03, 0.01, 0.2, call);
        // flat local vol makes the log-Euler step exact (constant sigma), so only sampling error remains
        CHECK(std::fabs(p - ref) <= 4.0 * se);
    }
}
