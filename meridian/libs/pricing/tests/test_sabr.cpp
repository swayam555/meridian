// SABR: limits [H], Hagan vs Obloj, Euler MC comparison [S], calibration round trip.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/rng.hpp>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/sabr.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_true;

TEST_CASE("SABR beta = 1, nu -> 0 gives the flat vol alpha [H]") {
    for (double K : {0.5, 0.8, 0.95, 1.0, 1.1, 1.5, 2.0}) {
        // abs 1e-7: the T bracket is 1 + (rho nu alpha / 4 + (2 - 3 rho^2) nu^2 / 24) T, about 1e-9 at nu = 1e-8
        CHECK(std::fabs(sabr_iv_hagan(1.0, K, 1.0, 0.2, 1.0, -0.3, 1e-8) - 0.2) <= 1e-7);
        CHECK(std::fabs(sabr_iv_obloj(1.0, K, 2.0, 0.2, 1.0, 0.4, 1e-8) - 0.2) <= 1e-7);
    }
    // nu = 0 exactly: z = 0, bracket 1, so alpha comes back to rounding level (beta = 1)
    CHECK(std::fabs(sabr_iv_hagan(1.0, 1.3, 1.0, 0.2, 1.0, 0.1, 0.0) - 0.2) <= 1e-15);
}

TEST_CASE("SABR ATM formula equals the K -> F limit of the general formula [H]") {
    for (double beta : {0.0, 0.3, 0.5, 1.0}) {
        for (auto f : {SabrFormula::Hagan, SabrFormula::Obloj}) {
            const double F = 0.8, alpha = 0.25 * std::pow(F, 1.0 - beta), rho = -0.35, nu = 0.7, T = 1.5;
            const double atm = sabr_iv(f, F, F, T, alpha, beta, rho, nu);
            for (double s : {-1e-8, 1e-8}) {
                const double v = sabr_iv(f, F, F * (1.0 + s), T, alpha, beta, rho, nu);
                // rel 1e-6: the ATM and general formulas differ by O(ln(F/K)) = 1e-8 relative (series switch for |z| < 1e-5)
                CHECK(std::fabs(v - atm) <= 1e-6 * atm);
            }
        }
    }
}

TEST_CASE("Obloj equals Hagan at beta = 1 and differs for beta < 1 [H / S]") {
    for (double K : {0.6, 0.9, 1.0, 1.2, 1.8}) {
        const double h = sabr_iv_hagan(1.0, K, 1.0, 0.22, 1.0, -0.4, 0.8), o = sabr_iv_obloj(1.0, K, 1.0, 0.22, 1.0, -0.4, 0.8);
        CHECK(std::fabs(h - o) <= 1e-13);  // algebraically the same expression (D = ln(F/K))
    }
    const double h = sabr_iv_hagan(1.0, 0.6, 1.0, 0.22, 0.5, -0.4, 0.8), o = sabr_iv_obloj(1.0, 0.6, 1.0, 0.22, 0.5, -0.4, 0.8);
    MESSAGE("beta = 0.5, K = 0.6: Hagan " << h << " Obloj " << o << " (difference " << (h - o) * 100 << " vol pts)");
    CHECK(h != o);
    CHECK(sabr_iv_obloj(1.0, 1.0, 1.0, 0.22, 0.5, -0.4, 0.8) == sabr_iv_hagan(1.0, 1.0, 1.0, 0.22, 0.5, -0.4, 0.8));
}

TEST_CASE("SABR rejects bad inputs") {
    CHECK_THROWS((void)sabr_iv_hagan(-1.0, 1.0, 1.0, 0.2, 0.5, 0.0, 0.3));
    CHECK_THROWS((void)sabr_iv_hagan(1.0, 1.0, 1.0, 0.2, 1.5, 0.0, 0.3));
    CHECK_THROWS((void)sabr_iv_obloj(1.0, 1.0, 1.0, 0.2, 0.5, 1.0, 0.3));
    CHECK_THROWS((void)sabr_iv_obloj(1.0, 1.0, 0.0, 0.2, 0.5, 0.0, 0.3));
}

TEST_CASE("SABR Euler MC vs Hagan (beta = 0.5, T = 1) [S: no published benchmark]") {
    const double F = 0.05, alpha = 0.045, beta = 0.5, rho = -0.3, nu = 0.4, T = 1.0;
    const int paths = 200000, steps = 200;
    const double Ks[3] = {0.045, 0.05, 0.055};
    double sum[3] = {0, 0, 0}, sq[3] = {0, 0, 0};
    qc::RngStream rng(2024, 0, 31);
    const double dt = T / steps, sdt = std::sqrt(dt);
    for (int p = 0; p < paths; ++p) {
        double f = F, a = alpha;
        for (int i = 0; i < steps && f > 0.0; ++i) {
            const double z2 = rng.normal(), z1 = rho * z2 + std::sqrt(1.0 - rho * rho) * rng.normal();
            f += a * std::pow(f, beta) * sdt * z1;  // absorbing at 0
            a *= std::exp(nu * sdt * z2 - 0.5 * nu * nu * dt);
        }
        f = std::max(f, 0.0);
        for (int j = 0; j < 3; ++j) {
            const double pay = std::max(f - Ks[j], 0.0);
            sum[j] += pay;
            sq[j] += pay * pay;
        }
    }
    double price[3];
    for (int j = 0; j < 3; ++j) {
        price[j] = sum[j] / paths;
        const double se = std::sqrt((sq[j] / paths - price[j] * price[j]) / paths);
        CHECK(std::isfinite(se));
        CHECK(se > 0.0);
        const auto ivmc = implied_vol(OptType::Call, price[j], F, Ks[j], T);
        const double iv_h = sabr_iv_hagan(F, Ks[j], T, alpha, beta, rho, nu);
        const double diff_pts = (ivmc.sigma - iv_h) * 100.0;
        MESSAGE("K = " << Ks[j] << ": MC iv " << ivmc.sigma << " Hagan " << iv_h << " diff " << diff_pts << " vol pts, price se "
                       << se);
        meridian::testing::soft_true("soft_sabr_mc_K" + std::to_string(j), std::fabs(diff_pts) < 0.5);
    }
    CHECK(price[0] > price[1]);  // calls decrease in K on common paths
    CHECK(price[1] > price[2]);
}

TEST_CASE("SABR calibration round trip [H: noise-free]") {
    struct Case {
        double F, beta, alpha, rho, nu, T;
        SabrFormula f;
    };
    const Case cases[] = {{1.0, 0.5, 0.25, -0.35, 0.6, 1.0, SabrFormula::Hagan},
                          {1.0, 1.0, 0.2, 0.2, 0.9, 0.5, SabrFormula::Hagan},
                          {0.05, 0.0, 0.0125, -0.5, 0.8, 2.0, SabrFormula::Hagan},
                          {1.0, 0.7, 0.3, -0.2, 0.4, 1.0, SabrFormula::Obloj}};
    for (const auto& c : cases) {
        std::vector<double> K, iv;
        for (double m : {0.7, 0.8, 0.9, 0.95, 1.0, 1.05, 1.1, 1.2, 1.35}) {
            K.push_back(c.F * m);
            iv.push_back(sabr_iv(c.f, c.F, c.F * m, c.T, c.alpha, c.beta, c.rho, c.nu));
        }
        const auto fit = sabr_calibrate(c.F, c.T, c.beta, K, iv, c.f);
        MESSAGE("beta " << c.beta << ": alpha " << fit.alpha << " rho " << fit.rho << " nu " << fit.nu << " rmse " << fit.rmse);
        CHECK(std::fabs(fit.alpha - c.alpha) <= 1e-6 * std::max(1.0, c.alpha));  // abs 1e-6, noise-free LM
        CHECK(std::fabs(fit.rho - c.rho) <= 1e-6);
        CHECK(std::fabs(fit.nu - c.nu) <= 1e-6);
        CHECK(fit.rmse < 1e-9);
    }
}
