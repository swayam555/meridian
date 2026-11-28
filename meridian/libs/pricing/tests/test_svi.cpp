// Raw SVI: derivatives, Durrleman g [H sign checks + independent mpmath minima], quasi-explicit calibration.
#include <cmath>
#include <cstring>
#include <meridian/testing/soft.hpp>
#include <qc/rng.hpp>
#include <qc/test.hpp>
#include <vector>

#include "meridian/numerics/optim.hpp"
#include "meridian/pricing/svi.hpp"

using namespace meridian::pricing;

namespace {
// Axel Vogt's raw SVI example (a, b, rho, m, sigma, T = 0.99): the well-known butterfly-arbitrage counterexample.
const SviRaw kVogt{-0.0410, 0.1331, 0.3060, 0.3586, 0.4153};
// Arbitrage-free slice (b (1 + |rho|) = 0.56 < 2 by Lee, g >= 0.0812 everywhere): the published Gatheral-Jacquier set
// could not be checked against the paper here, so this set was verified independently (mpmath, 40 digits).
const SviRaw kFree{0.04, 0.4, -0.4, 0.0, 0.1};
}  // namespace

TEST_CASE("SVI derivatives match finite differences") {
    for (double k : {-1.0, -0.2, 0.0, 0.35, 0.9}) {
        const double h = 1e-5;
        const double d1 = (svi_w(kVogt, k + h) - svi_w(kVogt, k - h)) / (2 * h);
        const double d2 = (svi_dw(kVogt, k + h) - svi_dw(kVogt, k - h)) / (2 * h);
        CHECK(std::fabs(d1 - svi_dw(kVogt, k)) <= 1e-9);  // central difference O(h^2 w''') ~ 1e-10
        CHECK(std::fabs(d2 - svi_d2w(kVogt, k)) <= 1e-9);
    }
}

TEST_CASE("SVI g [H]: flat slice has g = 1; arbitrage-free set has g >= 0; Vogt has min g < 0") {
    CHECK(svi_g(SviRaw{0.04, 0.0, 0.0, 0.0, 0.1}, 0.3) == doctest::Approx(1.0).epsilon(1e-15));  // w' = w'' = 0
    double min_free = 1e9, min_vogt = 1e9;
    for (int i = 0; i <= 2000; ++i) {
        const double k = -5.0 + 10.0 * i / 2000.0;
        min_free = std::min(min_free, svi_g(kFree, k));
        min_vogt = std::min(min_vogt, svi_g(kVogt, k));
    }
    CHECK(min_free >= 0.0);
    CHECK(min_vogt < 0.0);
    // Independently computed (mpmath, 40 digits): min g(Vogt) = -0.0328635735 at k = 0.8792625416; min g(kFree) = 0.0812002560.
    // abs 1e-8: Brent locates the minimum to about sqrt(eps) in k and g is flat there.
    const auto bv = meridian::numerics::brent_min([&](double k) { return svi_g(kVogt, k); }, 0.5, 1.3);
    const auto bf = meridian::numerics::brent_min([&](double k) { return svi_g(kFree, k); }, -0.8, -0.1);
    CHECK(std::fabs(svi_g(kVogt, bv.x) + 0.0328635735) <= 1e-8);
    CHECK(std::fabs(bv.x - 0.8792625416) <= 1e-5);
    CHECK(std::fabs(svi_g(kFree, bf.x) - 0.0812002560) <= 1e-8);
}

TEST_CASE("SVI domain check") {
    CHECK(svi_valid(kFree));
    CHECK_FALSE(svi_valid(SviRaw{-0.5, 0.4, -0.4, 0.0, 0.1}));  // min variance negative
    CHECK_FALSE(svi_valid(SviRaw{0.04, -0.4, 0.0, 0.0, 0.1}));
    CHECK_FALSE(svi_valid(SviRaw{0.04, 0.4, 1.0, 0.0, 0.1}));
    CHECK(std::isnan(svi_g(SviRaw{-1.0, 0.0, 0.0, 0.0, 0.1}, 0.0)));
}

namespace {
bool bits_equal(const SviRaw& x, const SviRaw& y) { return std::memcmp(&x, &y, sizeof x) == 0; }
std::vector<double> grid(double lo, double hi, int n) {
    std::vector<double> k(n);
    for (int i = 0; i < n; ++i) k[i] = lo + (hi - lo) * i / (n - 1);
    return k;
}
}  // namespace

TEST_CASE("SVI calibration recovers a noise-free slice: w RMSE < 1e-10 [H]") {
    const SviRaw truths[] = {{0.02, 0.3, -0.4, 0.05, 0.2},
                             {0.01, 0.15, 0.3, -0.1, 0.08},
                             {0.04, 0.4, -0.4, 0.0, 0.1},
                             {0.03, 0.25, -0.7, 0.2, 0.3}};
    for (const auto& t : truths) {
        const auto k = grid(-0.8, 0.8, 25);
        std::vector<double> w;
        for (double x : k) w.push_back(svi_w(t, x));
        const auto fit = svi_fit(k, w, 7);
        MESSAGE("truth (" << t.a << "," << t.b << "," << t.rho << "," << t.m << "," << t.sigma << ") -> (" << fit.params.a << ","
                          << fit.params.b << "," << fit.params.rho << "," << fit.params.m << "," << fit.params.sigma
                          << ") rmse " << fit.rmse);
        CHECK(fit.rmse < 1e-10);
        CHECK(svi_valid(fit.params));
        // determinism: same seed, same bits; svi_calibrate is the same fit
        CHECK(bits_equal(svi_calibrate(k, w, 7), fit.params));
    }
}

TEST_CASE("SVI calibration on noisy data stays valid and fits to the noise level") {
    const SviRaw t{0.02, 0.3, -0.4, 0.05, 0.2};
    const auto k = grid(-0.8, 0.8, 30);
    qc::RngStream rng(5, 0, 40);
    std::vector<double> w;
    for (double x : k) w.push_back(svi_w(t, x) + 1e-4 * rng.normal());
    const auto fit = svi_fit(k, w, 1);
    CHECK(svi_valid(fit.params));
    CHECK(fit.rmse < 2e-4);  // noise sd 1e-4: the fit cannot be much worse than the noise
    meridian::testing::soft_true("soft_svi_noisy_rmse_below_noise", fit.rmse < 1.2e-4);
}

TEST_CASE("SVI calibration rejects bad input") {
    const std::vector<double> k = {0, 1, 2}, w = {0.1, 0.2, 0.3};
    CHECK_THROWS((void)svi_fit(k, w, 1));
    const std::vector<double> k5 = {0, 1, 2, 3, 4}, w5 = {0.1, -0.2, 0.3, 0.2, 0.1};
    CHECK_THROWS((void)svi_fit(k5, w5, 1));
}
