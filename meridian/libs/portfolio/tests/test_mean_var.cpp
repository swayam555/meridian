#include <qc/test.hpp>

#include <algorithm>
#include <stdexcept>

#include "meridian/portfolio/markowitz.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using meridian::numerics::QpStatus;
using pt::Mat;
using pt::Vec;

TEST_CASE("mean-variance with budget only equals the Lagrangian closed form") {
    for (int k = 0; k < 30; ++k) {
        qc::RngStream rng(1204, static_cast<std::uint64_t>(k), 10);
        const int n = 2 + static_cast<int>(rng.uniform() * 19.0);
        const Mat S = pt::random_cov(rng, n);
        const Vec mu = pt::random_mu(rng, n);
        const double delta = 2.0 + 4.0 * rng.uniform();
        // delta S w = mu + eta 1 with 1'w = 1.
        const auto L = meridian::numerics::cholesky(S);
        REQUIRE(L.has_value());
        const Vec a = meridian::numerics::cholesky_solve(*L, mu);
        const Vec b = meridian::numerics::cholesky_solve(*L, Vec(mu.size(), 1.0));
        const double eta = (delta - pt::sum(a)) / pt::sum(b);
        Vec ref(mu.size());
        for (std::size_t i = 0; i < ref.size(); ++i) ref[i] = (a[i] + eta * b[i]) / delta;
        const Solution s = mean_variance(mu, S, delta, Constraints{});
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);
        pt::check_vec(s.w, ref, 1e-8);  // [H] closed form
        CHECK(std::fabs(s.exp_ret - meridian::numerics::dot(mu, ref)) <= 1e-8);
    }
}

TEST_CASE("long-only mean-variance equals an exhaustive support enumeration") {
    Constraints c;
    c.long_only = true;
    const Solution s = mean_variance(pt::market_mu(), pt::market_cov(), 3.0, c);
    REQUIRE(s.status == QpStatus::Solved);
    CHECK(s.kkt < 1e-8);
    // [H] numpy: KKT system solved on all 31 supports, best feasible one.
    pt::check_vec(s.w, {0.4756852343059241, 0.0, 0.2652519893899203, 0.0, 0.25906277630415564}, 1e-8);
}

TEST_CASE("frontier: min-var first, volatility non-decreasing in the target return") {
    Constraints c;
    c.long_only = true;
    const Mat S = pt::market_cov();
    const Vec mu = pt::market_mu();
    const auto f = efficient_frontier(mu, S, c, 25);
    REQUIRE(f.size() == 25);
    pt::check_vec(f.front().w, min_variance(S, c).w, 1e-12);
    for (std::size_t k = 0; k < f.size(); ++k) {
        INFO("point ", k);
        REQUIRE(f[k].status == QpStatus::Solved);
        CHECK(f[k].kkt < 1e-8);
        if (k > 0) {
            CHECK(f[k].vol >= f[k - 1].vol);          // [H] exact ordering
            CHECK(f[k].exp_ret >= f[k - 1].exp_ret);  // [H] exact ordering
        }
    }
    CHECK(std::fabs(f.back().exp_ret - 0.12) <= 1e-8);  // all in the highest-return asset
}

TEST_CASE("frontier without bounds satisfies the Merton hyperbola") {
    const Mat S = pt::market_cov();
    const Vec mu = pt::market_mu();
    const auto L = meridian::numerics::cholesky(S);
    REQUIRE(L.has_value());
    const Vec one(5, 1.0);
    const Vec x = meridian::numerics::cholesky_solve(*L, one), y = meridian::numerics::cholesky_solve(*L, mu);
    const double a = pt::sum(x), b = pt::sum(y), cc = meridian::numerics::dot(mu, y);
    const auto f = efficient_frontier(mu, S, Constraints{}, 8);
    REQUIRE(f.size() == 8);
    for (const Solution& s : f) {
        REQUIRE(s.status == QpStatus::Solved);
        const double var = (a * s.exp_ret * s.exp_ret - 2.0 * b * s.exp_ret + cc) / (a * cc - b * b);
        CHECK(std::fabs(s.vol * s.vol - var) <= 1e-8);  // [H] frontier closed form
    }
}

TEST_CASE("argument checks") {
    const Mat S = pt::market_cov();
    CHECK_THROWS_AS((void)mean_variance(pt::market_mu(), S, 0.0, Constraints{}), std::invalid_argument);
    CHECK_THROWS_AS((void)mean_variance(Vec(3, 0.1), S, 1.0, Constraints{}), std::invalid_argument);
    CHECK_THROWS_AS((void)efficient_frontier(pt::market_mu(), S, Constraints{}, 0), std::invalid_argument);
    CHECK(efficient_frontier(pt::market_mu(), S, Constraints{}, 1).size() == 1);
}
