// Characteristic functions: martingale identity phi(-i) = e^{(r-q)T}, cumulants against central differences of ln phi.
#include <cmath>
#include <complex>
#include <qc/rng.hpp>
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include "meridian/pricing/cf.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_near;
using cd = std::complex<double>;

namespace {
// Cumulants kappa_1, kappa_2 of Y from the 5-point central stencils of ln phi at 0, step h.
struct FdCum {
    double k1, k2;
};
FdCum fd_cumulants(const LogCf& cf, double h) {
    auto f = [&](double u) { return std::log(cf.phi(cd(u, 0.0))); };
    const cd d1 = (-f(2 * h) + 8.0 * f(h) - 8.0 * f(-h) + f(-2 * h)) / (12.0 * h);
    const cd d2 = (-f(2 * h) + 16.0 * f(h) + 16.0 * f(-h) - f(-2 * h)) / (12.0 * h * h);  // ln phi(0) = 0
    return {d1.imag(), -d2.real()};  // k1 = f'(0)/i, k2 = f''(0)/i^2
}
const HestonParams kFo{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
}  // namespace

TEST_CASE("martingale: phi(-i) = exp((r-q)T) for every model") {
    const double r = 0.04, q = 0.015, T = 1.7, want = std::exp((r - q) * T);
    const cd mi(0.0, -1.0);
    // abs 1e-12 (an exact identity of the drift-corrected CF; rounding of exp/log/pow gives ~1e-15)
    CHECK(std::abs(bs_cf(r, q, 0.3, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(heston_cf(r, q, kFo, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(vg_cf(r, q, 0.2, -0.1, 0.3, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(cgmy_cf(r, q, 0.5, 4.0, 6.0, 0.7, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(cgmy_cf(r, q, 1.0, 5.0, 5.0, 1.5, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(merton_cf(r, q, 0.2, 0.7, -0.15, 0.2, T)->phi(mi) - want) <= 1e-12);
    CHECK(std::abs(heston_cf(r, q, {1.0, 0.04, 1e-8, 0.0, 0.04}, T)->phi(mi) - want) <= 1e-12);  // sigma -> 0 branch
}

TEST_CASE("Heston martingale: 1 FO set + 20 seeded admissible sets, |phi(-i) - 1| <= 1e-12 (r = q = 0)") {
    const cd mi(0.0, -1.0);
    CHECK(std::abs(heston_cf(0, 0, kFo, 1.0)->phi(mi) - 1.0) <= 1e-12);
    for (int i = 0; i < 20; ++i) {
        qc::RngStream g(20260001, static_cast<std::uint64_t>(i), 10);
        auto U = [&](double lo, double hi) { return lo + (hi - lo) * g.uniform(); };
        const HestonParams p{U(0.3, 5.0), U(0.01, 0.3), U(0.05, 1.2), U(-0.95, 0.6), U(0.005, 0.3)};
        const double T = U(0.05, 5.0);
        const cd phi = heston_cf(0, 0, p, T)->phi(mi);
        INFO("set " << i << " kappa " << p.kappa << " sigma " << p.sigma << " rho " << p.rho << " T " << T);
        CHECK(std::abs(phi - 1.0) <= 1e-12);
        // drift-adjusted form: phi(-i) = e^{(r-q)T} for a nonzero drift
        CHECK(std::abs(heston_cf(0.03, 0.01, p, T)->phi(mi) - std::exp(0.02 * T)) <= 1e-12);
    }
}

TEST_CASE("Heston cumulants at the FO parameters") {
    const auto cf = heston_cf(0, 0, kFo, 1.0);
    // abs 1e-9: values re-derived from the corrected formula (research/02 section 1.2)
    CHECK(std::fabs(cf->c1() - (-0.0142898930)) <= 1e-9);
    CHECK(std::fabs(cf->c2() - 0.0315711520) <= 1e-9);
    // cross-check by 5-point central differences of ln phi, h = 1e-3, abs 1e-7
    const FdCum fd = fd_cumulants(*cf, 1e-3);
    CHECK(std::fabs(fd.k1 - cf->c1()) <= 1e-7);
    CHECK(std::fabs(fd.k2 - cf->c2()) <= 1e-7);
    // c4 is numerical; the research value 0.0074867822 carries a research tag only
    CHECK(cf->c4() > 0.0);
    CHECK(std::fabs(cf->c4() / 0.0074867822 - 1.0) <= 5.0 * 1e-2);  // hard backstop: gross bug only
    soft_near("heston_c4_fo", cf->c4(), 0.0074867822, 0.0, 1e-4);
}

TEST_CASE("Heston c2 matches differences on 10 seeded parameter sets (the corrected formula, not FO's printed one)") {
    for (int i = 0; i < 10; ++i) {
        qc::RngStream g(20260002, static_cast<std::uint64_t>(i), 10);
        auto U = [&](double lo, double hi) { return lo + (hi - lo) * g.uniform(); };
        const HestonParams p{U(0.5, 4.0), U(0.02, 0.2), U(0.1, 1.0), U(-0.9, 0.5), U(0.01, 0.2)};
        const auto cf = heston_cf(0.02, 0.005, p, U(0.25, 3.0));
        const FdCum fd = fd_cumulants(*cf, 1e-3);
        INFO("set " << i);
        CHECK(std::fabs(fd.k1 - cf->c1()) <= 1e-7);
        CHECK(std::fabs(fd.k2 - cf->c2()) <= 1e-7);
    }
}

TEST_CASE("Levy cumulants against central differences of ln phi") {
    const double r = 0.03, q = 0.01, T = 0.8;
    struct Case {
        std::unique_ptr<LogCf> cf;
        const char* name;
    };
    std::vector<Case> cs;
    cs.push_back({bs_cf(r, q, 0.25, T), "bs"});
    cs.push_back({vg_cf(r, q, 0.2, -0.12, 0.25, T), "vg"});
    cs.push_back({cgmy_cf(r, q, 0.8, 4.0, 6.0, 0.6, T), "cgmy0.6"});
    cs.push_back({cgmy_cf(r, q, 1.0, 5.0, 5.0, 1.5, T), "cgmy1.5"});
    cs.push_back({merton_cf(r, q, 0.2, 0.6, -0.1, 0.18, T), "merton"});
    for (const auto& c : cs) {
        const FdCum fd = fd_cumulants(*c.cf, 1e-3);
        INFO(c.name);
        CHECK(qc::test::close(fd.k1, c.cf->c1(), 1e-7, 1e-7));
        CHECK(qc::test::close(fd.k2, c.cf->c2(), 1e-7, 1e-7));
    }
    // BS has no excess cumulants
    CHECK(cs[0].cf->c4() == 0.0);
}

TEST_CASE("invalid arguments throw") {
    CHECK_THROWS_AS((void)(bs_cf(0, 0, 0.0, 1.0)), std::invalid_argument);
    CHECK_THROWS_AS((void)(heston_cf(0, 0, {1.0, 0.04, 0.5, 1.0, 0.04}, 1.0)), std::invalid_argument);
    CHECK_THROWS_AS((void)(heston_cf(0, 0, {1.0, 0.04, 0.5, -0.5, 0.04}, -1.0)), std::invalid_argument);
    CHECK_THROWS_AS((void)(vg_cf(0, 0, 0.2, 5.0, 0.2, 1.0)), std::invalid_argument);   // 1 - theta nu < 0
    CHECK_THROWS_AS((void)(cgmy_cf(0, 0, 1.0, 5.0, 0.9, 0.5, 1.0)), std::invalid_argument);  // M <= 1
    CHECK_THROWS_AS((void)(cgmy_cf(0, 0, 1.0, 5.0, 5.0, 2.0, 1.0)), std::invalid_argument);  // Y >= 2
    CHECK_THROWS_AS((void)(merton_cf(0, 0, 0.2, -1.0, 0.0, 0.1, 1.0)), std::invalid_argument);
}
