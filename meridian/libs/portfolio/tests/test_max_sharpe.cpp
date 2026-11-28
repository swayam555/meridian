#include <qc/test.hpp>

#include <algorithm>
#include <stdexcept>

#include "meridian/portfolio/markowitz.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using meridian::numerics::QpStatus;
using pt::Mat;
using pt::Vec;

TEST_CASE("unconstrained max Sharpe equals the closed form") {
    int checked = 0;
    for (int k = 0; k < 80; ++k) {
        qc::RngStream rng(1205, static_cast<std::uint64_t>(k), 10);
        const int n = 2 + static_cast<int>(rng.uniform() * 14.0);
        const Mat S = pt::random_cov(rng, n);
        const Vec mu = pt::random_mu(rng, n);
        const double rf = 0.005;
        const auto L = meridian::numerics::cholesky(S);
        REQUIRE(L.has_value());
        Vec e = mu;
        for (double& v : e) v -= rf;
        Vec ref = meridian::numerics::cholesky_solve(*L, e);
        const double den = pt::sum(ref);
        // The closed form is the maximiser only when 1'S^{-1}(mu - rf) > 0; skip near-zero denominators.
        double l1 = 0.0;
        for (const double v : ref) l1 += std::fabs(v);
        if (!(den > 0.05 * l1)) continue;
        for (double& v : ref) v /= den;
        const Solution s = max_sharpe(mu, S, rf, Constraints{});
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);
        pt::check_vec(s.w, ref, 1e-8);  // [H] abs 1e-8
        ++checked;
    }
    MESSAGE("max-Sharpe closed-form cases checked: " << checked);
    CHECK(checked >= 50);
}

TEST_CASE("long-only max Sharpe equals an exhaustive support enumeration") {
    Constraints c;
    c.long_only = true;
    const Solution a = max_sharpe(pt::market_mu(), pt::market_cov(), 0.03, c);
    REQUIRE(a.status == QpStatus::Solved);
    CHECK(a.kkt < 1e-8);
    // [H] numpy: min y'Sy s.t. (mu - rf)'y = 1 solved on all 31 supports, w = y / 1'y.
    pt::check_vec(a.w, {0.4892703862660949, 0.0, 0.2575107296137336, 0.0, 0.2532188841201715}, 1e-8);
    const Solution b = max_sharpe(pt::market_mu(), pt::market_cov(), 0.06, c);
    REQUIRE(b.status == QpStatus::Solved);
    pt::check_vec(b.w, {0.0, 0.0, 3.0 / 7.0, 0.0, 4.0 / 7.0}, 1e-8);
}

TEST_CASE("max Sharpe beats every frontier point") {
    Constraints c;
    c.long_only = true;
    c.hi.assign(5, 0.4);
    const Mat S = pt::market_cov();
    const Vec mu = pt::market_mu();
    const Solution s = max_sharpe(mu, S, 0.03, c);
    REQUIRE(s.status == QpStatus::Solved);
    CHECK(std::fabs(pt::sum(s.w) - 1.0) <= 1e-9);
    for (const double w : s.w) CHECK((w >= -1e-9 && w <= 0.4 + 1e-9));
    const double best = (s.exp_ret - 0.03) / s.vol;
    for (const Solution& p : efficient_frontier(mu, S, c, 15)) CHECK((p.exp_ret - 0.03) / p.vol <= best + 1e-8);
}

TEST_CASE("no attainable maximum") {
    const Mat S = pt::market_cov();
    Constraints c;
    c.long_only = true;
    const Solution none = max_sharpe(pt::market_mu(), S, 0.20, c);  // every excess return is negative
    CHECK(none.status == QpStatus::PrimalInfeasible);
    CHECK(none.w.empty());
    // Two uncorrelated assets with 1'S^{-1}(mu - rf) < 0: the supremum needs unbounded leverage.
    const Solution unb = max_sharpe({0.05, -0.20}, Mat::identity(2), 0.0, Constraints{});
    CHECK(unb.status == QpStatus::DualInfeasible);
    CHECK(unb.w.empty());
    Constraints no_budget;
    no_budget.budget = false;
    CHECK_THROWS_AS((void)max_sharpe(pt::market_mu(), S, 0.0, no_budget), std::invalid_argument);
}
