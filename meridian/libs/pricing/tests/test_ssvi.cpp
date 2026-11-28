// SSVI: Gatheral-Jacquier conditions at their boundaries [H], raw-SVI equivalence, calendar, calibration.
#include <cmath>
#include <meridian/testing/soft.hpp>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/arbitrage.hpp"
#include "meridian/pricing/ssvi.hpp"

using namespace meridian::pricing;
using meridian::testing::soft_true;

namespace {
// min over a k grid and a theta grid of the Durrleman g of the SSVI slices
double min_g(const SsviParams& p, double k_lim, double th_lo, double th_hi) {
    double m = 1e300;
    for (int j = 0; j <= 40; ++j) {
        const double th = th_lo * std::pow(th_hi / th_lo, j / 40.0);
        for (int i = 0; i <= 4000; ++i) m = std::min(m, ssvi_g(p, th, -k_lim + 2 * k_lim * i / 4000.0));
    }
    return m;
}
}  // namespace

TEST_CASE("SSVI butterfly sufficient condition at the boundary [H]: rho = 0, theta phi^2 = 3.99 / 4.01") {
    // exact booleans: 3.99 < 4 <= 4.01 (the margin is 0.25%); theta phi = 2 < 4 in both
    const double theta = 1.0;
    CHECK(ssvi_butterfly_condition(theta, std::sqrt(3.99 / theta), 0.0));
    CHECK_FALSE(ssvi_butterfly_condition(theta, std::sqrt(4.01 / theta), 0.0));
    CHECK(ssvi_butterfly_condition(theta, std::sqrt(4.0 / theta), 0.0));  // theta phi^2 <= 4 holds with equality
    // the other leg: theta phi (1 + |rho|) < 4 is strict
    CHECK(ssvi_butterfly_condition(1.0, 3.99 / 1.5, 0.5) == (3.99 / 1.5 * 1.0 * 1.5 < 4.0 && 1.0 * std::pow(3.99 / 1.5, 2) * 1.5 <= 4.0));
    CHECK_FALSE(ssvi_butterfly_condition(2.0, 2.0, 0.0));  // theta phi = 4 is not < 4
    // a passing slice really is free of butterfly arbitrage
    CHECK(ssvi_g(SsviParams{0.0, 1.0, 0.5}, theta, 0.0) > 0.0);
}

TEST_CASE("SSVI power-law family passes iff eta (1 + |rho|) <= 2 (gamma <= 1/2) [H]") {
    for (double rho : {-0.7, -0.3, 0.0, 0.5, 0.9}) {
        for (double gamma : {0.1, 0.25, 0.5}) {
            const double f = 1.0 + std::fabs(rho);
            CHECK(ssvi_sufficient_no_arb(SsviParams{rho, 1.99 / f, gamma}));
            CHECK_FALSE(ssvi_sufficient_no_arb(SsviParams{rho, 2.01 / f, gamma}));
            CHECK(ssvi_sufficient_no_arb(SsviParams{rho, 2.0 / f, gamma}));
            // numerical g >= 0 for all theta in [1e-3, 1e3], |k| <= 20 (the theorem is a proof: this checks the code)
            CHECK(min_g(SsviParams{rho, 1.99 / f, gamma}, 20.0, 1e-3, 1e3) >= 0.0);
        }
    }
    // gamma > 1/2: theta phi^2 -> infinity as theta -> 0 and the surface has butterfly arbitrage at small theta,
    // whatever eta (corrects research/02 section 2.2, which allows every gamma in (0,1))
    CHECK_FALSE(ssvi_sufficient_no_arb(SsviParams{-0.3, 1.0, 0.7}));
    CHECK(min_g(SsviParams{-0.3, 1.0, 0.7}, 60.0, 1e-4, 10.0) < 0.0);
    CHECK_FALSE(ssvi_sufficient_no_arb(SsviParams{1.0, 1.0, 0.3}));    // |rho| = 1 is outside
    CHECK_FALSE(ssvi_sufficient_no_arb(SsviParams{0.0, -1.0, 0.3}));
}

TEST_CASE("sufficient is not iff: a set failing the check with g >= 0 everywhere [S print]") {
    // eta (1 + |rho|) = 2.21 > 2, but Thm 4.2 holds at every theta (theta phi^2 (1 + |rho|) = 2.87 / (1 + theta) < 4)
    const SsviParams p{-0.7, 1.3, 0.5};
    CHECK_FALSE(ssvi_sufficient_no_arb(p));
    const double m = min_g(p, 20.0, 1e-3, 1e3);
    MESSAGE("rho -0.7 eta 1.3 gamma 0.5: sufficient check false, numerical min g = " << m);
    CHECK(m >= 0.0);
    // rho = 0 with constant-phi style: theta = 1, theta phi^2 = 4.5 fails the condition, yet g >= 0 (so the condition is
    // not a boundary of arbitrage; the research claim "g >= 0 iff theta phi^2 <= 4" only holds at theta = 4 where it is Lee's bound)
    CHECK_FALSE(ssvi_butterfly_condition(1.0, std::sqrt(4.5), 0.0));
    const SviRaw raw{0.5, 0.5 * std::sqrt(4.5), 0.0, 0.0, 1.0 / std::sqrt(4.5)};
    double mg = 1e9;
    for (int i = 0; i <= 4000; ++i) mg = std::min(mg, svi_g(raw, -30 + 60.0 * i / 4000));
    soft_true("soft_ssvi_failing_condition_still_arb_free", mg >= 0.0);
}

TEST_CASE("SSVI slice equals its raw-SVI form exactly [H]") {
    const SsviParams p{-0.3, 1.0, 0.5};
    for (double th : {0.01, 0.1, 0.5, 2.0}) {
        const SviRaw r = ssvi_to_raw(p, th);
        CHECK(svi_valid(r));
        for (double k : {-3.0, -0.5, 0.0, 0.2, 1.7}) {
            CHECK(std::fabs(ssvi_w(p, th, k) - svi_w(r, k)) <= 1e-14);
            CHECK(std::fabs(ssvi_dw(p, th, k) - svi_dw(r, k)) <= 1e-14);
            CHECK(std::fabs(ssvi_d2w(p, th, k) - svi_d2w(r, k)) <= 1e-13);
            CHECK(std::fabs(ssvi_g(p, th, k) - svi_g(r, k)) <= 1e-12);
        }
        CHECK(std::fabs(ssvi_w(p, th, 0.0) - th) <= 1e-15);  // theta is the ATM total variance (by construction)
    }
}

TEST_CASE("SSVI calendar: increasing theta passes, swapped slices are caught [H boolean]") {
    const SsviParams p{-0.3, 1.0, 0.5};
    const std::vector<double> up = {0.02, 0.05, 0.1, 0.2, 0.4};
    const auto ok = check_ssvi(p, up, -2.0, 2.0, 401);
    CHECK(ok.calendar_ok);
    CHECK(ok.butterfly_ok);
    CHECK(ok.max_calendar_violation <= 0.0);
    std::vector<double> swapped = up;
    std::swap(swapped[1], swapped[2]);
    const auto bad = check_ssvi(p, swapped, -2.0, 2.0, 401);
    CHECK_FALSE(bad.calendar_ok);
    CHECK(bad.max_calendar_violation > 1e-3);
    for (double th : {0.001, 0.05, 1.0, 20.0}) CHECK(ssvi_calendar_condition(p, th));
}

TEST_CASE("SSVI calibration recovers a noise-free surface") {
    const SsviParams truth{-0.3, 1.0, 0.5};
    std::vector<SsviQuote> q;
    for (double th : {0.02, 0.05, 0.1, 0.2, 0.4}) {
        for (double k : {-0.6, -0.4, -0.2, -0.1, 0.0, 0.1, 0.2, 0.4}) q.push_back({th, k, ssvi_w(truth, th, k)});
    }
    const auto fit = ssvi_calibrate(q);
    MESSAGE("SSVI fit: rho " << fit.params.rho << " eta " << fit.params.eta << " gamma " << fit.params.gamma << " rmse " << fit.rmse);
    CHECK(fit.rmse < 1e-10);
    CHECK(std::fabs(fit.params.rho - truth.rho) <= 1e-6);
    CHECK(std::fabs(fit.params.eta - truth.eta) <= 1e-6);
    CHECK(std::fabs(fit.params.gamma - truth.gamma) <= 1e-6);
    CHECK_THROWS((void)ssvi_calibrate(std::span<const SsviQuote>(q.data(), 2)));
}
