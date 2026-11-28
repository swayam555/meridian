#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/portfolio/kelly.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using meridian::numerics::QpStatus;
using pt::Mat;
using pt::Vec;

TEST_CASE("binary Kelly oracle") {
    const double f = kelly_binary(0.6, 1.0);
    CHECK(std::fabs(f - 0.2) <= 1e-7);  // [H]
    const double g = kelly_growth_binary(0.6, 1.0, f);
    CHECK(std::fabs(g - 0.0201355) <= 1e-7);  // [H] 7 decimals
    CHECK(std::fabs(g - (0.6 * std::log(1.2) + 0.4 * std::log(0.8))) <= 1e-15);
    MESSAGE("binary: f* = " << f << ", g = " << g);
    CHECK(g > kelly_growth_binary(0.6, 1.0, f - 0.01));
    CHECK(g > kelly_growth_binary(0.6, 1.0, f + 0.01));
    CHECK(kelly_binary(0.4, 1.0) == 0.0);
    CHECK(std::isinf(kelly_growth_binary(0.6, 1.0, 1.0)));
    CHECK(kelly_growth_binary(1.0, 1.0, 0.5) == doctest::Approx(std::log(1.5)));
    CHECK_THROWS_AS((void)kelly_binary(1.5, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)kelly_binary(0.5, 0.0), std::invalid_argument);
}

TEST_CASE("Gaussian Kelly oracle") {
    const double f = kelly_gaussian(0.06, 0.2);
    CHECK(std::fabs(f - 1.5) <= 1e-12);                                             // [H]
    CHECK(std::fabs(kelly_growth_gaussian(0.06, 0.2, f) - 0.045) <= 1e-12);         // [H]
    CHECK(std::fabs(kelly_growth_gaussian(0.06, 0.2, 0.5 * f) - 0.03375) <= 1e-12);  // [H]
    CHECK_THROWS_AS((void)kelly_gaussian(0.1, 0.0), std::invalid_argument);
}

TEST_CASE("multi-asset Kelly without constraints is fraction * cov^-1 mu") {
    const Mat S = pt::market_cov();
    const Vec mu = pt::market_mu();
    const auto L = meridian::numerics::cholesky(S);
    REQUIRE(L.has_value());
    const Vec full = meridian::numerics::cholesky_solve(*L, mu);
    Constraints c;
    c.budget = false;
    for (const double fraction : {1.0, 0.5, 0.25}) {
        const Solution s = kelly_multi(mu, S, fraction, c);
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);
        Vec ref = full;
        for (double& v : ref) v *= fraction;
        pt::check_vec(s.w, ref, 1e-9);
    }
    const Solution one = kelly_multi({0.06}, [] {
        Mat m(1, 1);
        m(0, 0) = 0.04;
        return m;
    }(), 1.0, c);
    REQUIRE(one.status == QpStatus::Solved);
    CHECK(std::fabs(one.w[0] - 1.5) <= 1e-12);
}

TEST_CASE("multi-asset Kelly under a leverage cap") {
    Constraints c;
    c.budget = false;
    c.long_only = true;
    c.A_ineq = Mat(1, 5);
    for (double& v : c.A_ineq.a) v = 1.0;
    c.b_ineq = {1.0};
    const Solution s = kelly_multi(pt::market_mu(), pt::market_cov(), 1.0, c);
    REQUIRE(s.status == QpStatus::Solved);
    CHECK(s.kkt < 1e-8);
    CHECK(pt::sum(s.w) <= 1.0 + 1e-9);
    for (const double w : s.w) CHECK(w >= -1e-9);
    CHECK_THROWS_AS((void)kelly_multi(pt::market_mu(), pt::market_cov(), 0.0, c), std::invalid_argument);
}
