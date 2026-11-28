// Rough Heston: fractional Adams against the Mittag-Leffler solution, nu = 0 closed forms, a power-series solution of
// the fractional Riccati, the alpha = 1 (classical Heston) limit and basic CF properties.
#include <cmath>
#include <complex>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#include "meridian/numerics/special.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/rough_heston.hpp"

using namespace meridian::pricing;
using meridian::numerics::mittag_leffler;
using cd = std::complex<double>;

namespace {
const HestonParams kFo{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};  // Fang-Oosterlee
const RoughHestonParams kFoAsRough{1.0, 1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
const RoughHestonParams kRough{0.62, 0.1, 0.3156, 0.331, -0.681, 0.0392};
}  // namespace

TEST_CASE("Adams scheme on D^alpha h = c - lambda h against Mittag-Leffler [H identity, S rates]") {
    const double alpha = 0.75, lambda = 1.3;
    const cd c(0.5, -0.3);
    const cd exact = c * mittag_leffler(alpha, alpha + 1.0, cd(-lambda, 0.0));
    const int Ns[] = {50, 100, 200, 400, 800};
    const double research[] = {3.7e-5, 1.1e-5, 3.2e-6, 9.6e-7, 2.9e-7};
    double prev = 1.0;
    for (int i = 0; i < 5; ++i) {
        const double err = std::abs(fractional_riccati_adams_test(alpha, c, lambda, 1.0, Ns[i]) - exact);
        MESSAGE("N " << Ns[i] << " error " << err << " ratio " << (i ? prev / err : 0.0));
        CHECK(err <= prev);
        meridian::testing::soft_near("adams_ml_error_N" + std::to_string(Ns[i]), err, research[i], 0.0, 0.05);
        prev = err;
    }
    CHECK(prev < 1e-5);
}

TEST_CASE("nu = 0: the Riccati solution is a Mittag-Leffler function, abs 1e-6 at N = 800 [H]") {
    const RoughHestonParams p{0.62, 0.5, 0.04, 0.0, -0.7, 0.04};
    const cd i(0.0, 1.0);
    for (cd a : {cd(0.5, 0.0), cd(1.0, 0.0), cd(3.0, 0.0), cd(2.0, -0.5)}) {
        const auto h = rough_heston_riccati(p, a, 1.0, 800);
        const cd want = 0.5 * (-a * a - i * a) * mittag_leffler(p.alpha, p.alpha + 1.0, cd(-p.lambda, 0.0));
        MESSAGE("a " << a.real() << "," << a.imag() << " error " << std::abs(h.back() - want));
        CHECK(std::abs(h.back() - want) <= 1e-6);
    }
}

TEST_CASE("nu = 0: variance is deterministic, so the CF is Gaussian with int E[V] [H]") {
    const RoughHestonParams p{0.62, 0.5, 0.09, 0.0, -0.7, 0.04};
    const double T = 1.5, r = 0.03, q = 0.01;
    const double z = -p.lambda * std::pow(T, p.alpha);
    const double W = p.theta * T + (p.v0 - p.theta) * T * mittag_leffler(p.alpha, 2.0, cd(z, 0.0)).real();
    const auto cf = rough_heston_cf(r, q, p, T, 800);
    const cd i(0.0, 1.0);
    for (double u : {0.5, 1.0, 3.0, 8.0}) {
        const cd want = std::exp(i * u * ((r - q) * T - 0.5 * W) - 0.5 * W * u * u);
        CHECK(std::abs(cf->phi(u) - want) <= 1e-6);
    }
    CHECK(std::fabs(cf->c1() - ((r - q) * T - 0.5 * W)) <= 1e-6);
    CHECK(std::fabs(cf->c2() - W) <= 1e-6);
}

TEST_CASE("full nonlinear Riccati against its fractional power series at short T [H: second method]") {
    // h = sum_k beta_k t^{k alpha}; matching D^alpha h = c0 + b h + g h^2 term by term gives the recursion below.
    const double T = 0.1, alpha = kRough.alpha;
    const cd i(0.0, 1.0);
    for (double a : {0.5, 2.0, 5.0}) {
        const cd c0 = -0.5 * (a * a + i * a), b = i * a * kRough.rho * kRough.nu - kRough.lambda;
        const double g = 0.5 * kRough.nu * kRough.nu;
        const int K = 40;
        std::vector<cd> beta(K + 1);
        beta[1] = c0 / std::tgamma(alpha + 1.0);
        for (int k = 1; k < K; ++k) {
            cd quad = 0.0;
            for (int j = 1; j < k; ++j) quad += beta[j] * beta[k - j];
            const double ratio = std::exp(std::lgamma(k * alpha + 1.0) - std::lgamma((k + 1) * alpha + 1.0));
            beta[k + 1] = ratio * (b * beta[k] + g * quad);
        }
        cd series = 0.0;
        for (int k = 1; k <= K; ++k) series += beta[k] * std::pow(T, k * alpha);
        REQUIRE(std::abs(beta[K]) * std::pow(T, K * alpha) < 1e-12);  // the series has converged
        const auto h = rough_heston_riccati(kRough, a, T, 800);
        MESSAGE("a " << a << " series error " << std::abs(h.back() - series) << " |h| " << std::abs(series));
        CHECK(std::abs(h.back() - series) <= 1e-5);
    }
}

TEST_CASE("alpha = 1 reproduces the classical Heston COS price, abs 1e-6 at 2000 Adams steps [H]") {
    const CosConfig cos{256, 12.0, true};
    const auto rough = rough_heston_cf(0.0, 0.0, kFoAsRough, 1.0, 2000);
    const auto heston = heston_cf(0.0, 0.0, kFo, 1.0);
    for (double u : {0.5, 2.0, 10.0, 30.0}) CHECK(std::abs(rough->phi(u) - heston->phi(u)) <= 5e-6);
    const double got = cos_price(*rough, 100, 100, 0, 0, true, cos);
    const double want = cos_price(*heston, 100, 100, 0, 0, true, cos);
    MESSAGE("rough(alpha=1) " << got << " heston " << want << " diff " << got - want);
    CHECK(std::fabs(got - want) <= 1e-6);
    CHECK(std::fabs(rough->c1() - heston->c1()) <= 1e-6);
    CHECK(std::fabs(rough->c2() - heston->c2()) <= 1e-6);
}

TEST_CASE("martingale: phi(-i) = exp((r - q) T) within 1e-8 at N = 400, and phi(0) = 1") {
    const auto cf = rough_heston_cf(0.05, 0.02, kRough, 2.0, 400);
    const cd mart = cf->phi(cd(0.0, -1.0)) * std::exp(-(0.05 - 0.02) * 2.0);
    CHECK(std::abs(mart - cd(1.0, 0.0)) <= 1e-8);
    CHECK(std::abs(cf->phi(0.0) - cd(1.0, 0.0)) <= 1e-12);
    // Away from the point where the Riccati vanishes identically: phi(u - i) is continuous there.
    CHECK(std::abs(cf->phi(cd(1e-6, -1.0)) * std::exp(-0.06) - cd(1.0, 0.0)) <= 1e-5);
}

TEST_CASE("large arguments stay finite and bounded; unresolvable or invalid inputs throw") {
    const auto cf = rough_heston_cf(0.0, 0.0, kRough, 1.0, 200);
    for (double u = 1.0; u < 5000.0; u *= 1.7) {
        const double m = std::abs(cf->phi(u));
        CHECK(std::isfinite(m));
        CHECK(m <= 1.0 + 1e-9);
    }
    RoughHestonParams stiff = kRough;
    stiff.lambda = 1e5;
    CHECK_THROWS_AS((void)rough_heston_cf(0, 0, stiff, 1.0, 200), std::runtime_error);
    RoughHestonParams bad = kRough;
    bad.alpha = 0.5;
    CHECK_THROWS_AS((void)rough_heston_cf(0, 0, bad, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)rough_heston_cf(0, 0, kRough, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)fractional_riccati_adams_test(0.75, 1.0, 1.0, 1.0, 0), std::invalid_argument);
}
