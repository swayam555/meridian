#include <qc/test.hpp>

#include <algorithm>
#include <string>

#include <meridian/testing/prop.hpp>

#include "meridian/portfolio/markowitz.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using meridian::numerics::QpStatus;
using pt::Mat;
using pt::Vec;

static double traded(const Vec& w, const Vec& p) {
    double s = 0.0;
    for (std::size_t i = 0; i < w.size(); ++i) s += std::fabs(w[i] - p[i]);
    return s;
}

TEST_CASE("a binding turnover limit is respected and binds") {
    const Mat S = pt::market_cov();
    Constraints c;
    c.long_only = true;
    c.w_prev = Vec(5, 0.2);
    const Solution freeSol = min_variance(S, c);
    REQUIRE(freeSol.status == QpStatus::Solved);
    const double full = traded(freeSol.w, c.w_prev);
    REQUIRE(full > 0.3);
    double prev_vol = 1e9;
    for (const double limit : {0.0, 0.05, 0.1, 0.3, full + 0.1}) {
        c.max_turnover = limit;
        const Solution s = min_variance(S, c);
        INFO("limit ", limit, " traded ", s.w.empty() ? -1.0 : traded(s.w, c.w_prev), " kkt ", s.kkt);
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);
        CHECK(traded(s.w, c.w_prev) <= limit + 1e-8);  // [H]
        CHECK(std::fabs(pt::sum(s.w) - 1.0) <= 1e-9);
        if (limit < full) CHECK(traded(s.w, c.w_prev) >= limit - 1e-8);  // convex: it binds
        CHECK(s.vol <= prev_vol + 1e-12);
        prev_vol = s.vol;
    }
    pt::check_vec(min_variance(S, c).w, freeSol.w, 1e-12);  // slack limit: unchanged
}

TEST_CASE("two assets: the limited trade is half the limit each way") {
    Mat S(2, 2);
    S(0, 0) = 0.01;
    S(1, 1) = 0.09;
    Constraints c;
    c.w_prev = {0.5, 0.5};
    c.max_turnover = 0.2;  // unconstrained optimum is (0.9, 0.1)
    const Solution s = min_variance(S, c);
    REQUIRE(s.status == QpStatus::Solved);
    pt::check_vec(s.w, {0.6, 0.4}, 1e-8);  // [H] by hand
}

TEST_CASE("turnover too small to reach the budget is infeasible") {
    Constraints c;
    c.w_prev = Vec(5, 0.0);
    c.max_turnover = 0.5;  // but the weights must sum to 1
    const Solution s = min_variance(pt::market_cov(), c);
    CHECK(s.status == QpStatus::PrimalInfeasible);
    CHECK(s.w.empty());
}

TEST_CASE("turnover with max Sharpe and the frontier") {
    const Mat S = pt::market_cov();
    const Vec mu = pt::market_mu();
    Constraints c;
    c.long_only = true;
    c.w_prev = Vec(5, 0.2);
    c.max_turnover = 0.3;
    const Solution s = max_sharpe(mu, S, 0.03, c);
    INFO("status ", static_cast<int>(s.status), " kkt ", s.kkt);
    REQUIRE(s.status == QpStatus::Solved);
    CHECK(s.kkt < 1e-8);
    CHECK(traded(s.w, c.w_prev) <= 0.3 + 1e-8);
    CHECK(std::fabs(pt::sum(s.w) - 1.0) <= 1e-9);
    const auto f = efficient_frontier(mu, S, c, 10);
    for (const Solution& p : f) {
        REQUIRE(p.status == QpStatus::Solved);
        CHECK(p.kkt < 1e-8);
        INFO("frontier excess ", traded(p.w, c.w_prev) - 0.3, " sum ", pt::sum(p.w) - 1.0, " kkt ", p.kkt, " ret ", p.exp_ret);
        CHECK(traded(p.w, c.w_prev) <= 0.3 + 1e-8);
        CHECK((p.exp_ret - 0.03) / p.vol <= (s.exp_ret - 0.03) / s.vol + 1e-8);
    }
}

TEST_CASE("P: random problems respect the turnover limit") {
    struct In {
        Mat S;
        Vec mu, prev;
        double limit;
    };
    meridian::testing::for_all<In>(
        "turnover", 1209, 80, 15,
        [](qc::RngStream& rng, int size) {
            const int n = size + 1;
            In in{pt::random_cov(rng, n), pt::random_mu(rng, n), Vec(static_cast<std::size_t>(n), 1.0 / n), 0.0};
            in.limit = rng.uniform();
            return in;
        },
        [](const In& in, std::string& why) {
            Constraints c;
            c.long_only = true;
            c.w_prev = in.prev;
            c.max_turnover = in.limit;
            const Solution s = mean_variance(in.mu, in.S, 3.0, c);
            if (s.status != QpStatus::Solved || !(s.kkt < 1e-8)) {
                why = "status " + std::to_string(static_cast<int>(s.status)) + " kkt " + std::to_string(s.kkt);
                return false;
            }
            why = "traded " + std::to_string(traded(s.w, in.prev));
            return traded(s.w, in.prev) <= in.limit + 1e-8 && std::fabs(pt::sum(s.w) - 1.0) <= 1e-9 &&
                   *std::min_element(s.w.begin(), s.w.end()) >= -1e-9;
        },
        [](const In& in) { return "n=" + std::to_string(in.mu.size()) + " limit=" + std::to_string(in.limit); });
}
