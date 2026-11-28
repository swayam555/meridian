#include <qc/test.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>

#include <meridian/testing/prop.hpp>

#include "meridian/portfolio/markowitz.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using meridian::numerics::QpStatus;
using pt::Mat;
using pt::Vec;

TEST_CASE("min-var with budget only equals the closed form on 50 random SPD matrices") {
    double worst = 0.0, worst_kkt = 0.0;
    for (int c = 0; c < 50; ++c) {
        qc::RngStream rng(1201, static_cast<std::uint64_t>(c), 10);
        const int n = 2 + static_cast<int>(rng.uniform() * 29.0);  // 2..30
        const Mat S = pt::random_cov(rng, n);
        const Vec ref = min_variance_closed_form(S);
        const Solution s = min_variance(S, Constraints{});
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);  // [H] KKT
        pt::check_vec(s.w, ref, 1e-8);  // [H] abs 1e-8 (ADMM + polish)
        for (std::size_t i = 0; i < ref.size(); ++i) worst = std::max(worst, std::fabs(s.w[i] - ref[i]));
        worst_kkt = std::max(worst_kkt, s.kkt);
        CHECK(std::isnan(s.exp_ret));
    }
    MESSAGE("min-var worst |w - closed form| = " << worst << ", worst kkt = " << worst_kkt);
}

// The test builds the active-set problem itself: CE = budget, CI = identity.
static Vec long_only_reference(const Mat& S) {
    const int n = S.rows;
    const Mat CE = [&] {
        Mat m(1, n);
        for (double& v : m.a) v = 1.0;
        return m;
    }();
    const auto r = meridian::numerics::qp_active_set(S, Vec(static_cast<std::size_t>(n), 0.0), CE, Vec{1.0},
                                                     Mat::identity(n), Vec(static_cast<std::size_t>(n), 0.0));
    REQUIRE(r.status == QpStatus::Solved);
    return r.x;
}

TEST_CASE("long-only min-var: feasible and equal to the active-set reference") {
    Constraints c;
    c.long_only = true;
    for (int k = 0; k < 50; ++k) {
        qc::RngStream rng(1202, static_cast<std::uint64_t>(k), 10);
        const int n = 2 + static_cast<int>(rng.uniform() * 29.0);
        const Mat S = pt::random_cov(rng, n);
        const Solution s = min_variance(S, c);
        REQUIRE(s.status == QpStatus::Solved);
        CHECK(s.kkt < 1e-8);
        CHECK(*std::min_element(s.w.begin(), s.w.end()) >= -1e-10);  // [H]
        CHECK(std::fabs(pt::sum(s.w) - 1.0) <= 1e-10);              // [H]
        pt::check_vec(s.w, long_only_reference(S), 1e-7);            // [H]
    }
}

TEST_CASE("covariance units do not matter") {
    Mat S = pt::market_cov();
    const Solution a = min_variance(S, Constraints{});
    for (double& v : S.a) v *= 1e-6;  // daily-return sized variances
    const Solution b = min_variance(S, Constraints{});
    REQUIRE(b.status == QpStatus::Solved);
    pt::check_vec(b.w, a.w, 1e-8);
    CHECK(std::fabs(b.vol - a.vol * 1e-3) <= 1e-12);
}

TEST_CASE("box, equality and inequality constraints are honoured") {
    const Mat S = pt::market_cov();
    Constraints c;
    c.lo.assign(5, 0.05);
    c.hi.assign(5, 0.35);
    c.A_eq = Mat(1, 5);
    c.A_eq(0, 3) = 1.0;
    c.A_eq(0, 4) = 1.0;
    c.b_eq = {0.3};
    c.A_ineq = Mat(1, 5);
    c.A_ineq(0, 0) = 1.0;
    c.b_ineq = {0.2};
    const Solution s = min_variance(S, c);
    REQUIRE(s.status == QpStatus::Solved);
    CHECK(s.kkt < 1e-8);
    for (const double w : s.w) CHECK((w >= 0.05 - 1e-9 && w <= 0.35 + 1e-9));
    CHECK(std::fabs(s.w[3] + s.w[4] - 0.3) <= 1e-9);
    CHECK(s.w[0] <= 0.2 + 1e-9);
    CHECK(std::fabs(pt::sum(s.w) - 1.0) <= 1e-9);
}

TEST_CASE("infeasible and invalid inputs") {
    const Mat S = pt::market_cov();
    Constraints c;
    c.hi.assign(5, 0.1);  // cannot sum to 1
    const Solution s = min_variance(S, c);
    CHECK(s.status == QpStatus::PrimalInfeasible);
    CHECK(s.w.empty());
    Constraints bad;
    bad.lo = {0.0};
    CHECK_THROWS_AS((void)min_variance(S, bad), std::invalid_argument);
    CHECK_THROWS_AS((void)min_variance(Mat(2, 3), Constraints{}), std::invalid_argument);
    Mat neg = Mat::identity(2);
    neg(1, 1) = -1.0;
    CHECK(min_variance(neg, Constraints{}).status == QpStatus::NonConvex);
}

TEST_CASE("P-17: optimiser outputs satisfy their constraints") {
    struct In {
        Mat S;
        Vec mu;
        double cap;
    };
    meridian::testing::for_all<In>(
        "portfolio_constraints", 1203, 60, 20,
        [](qc::RngStream& rng, int size) {
            const int n = size + 1;
            In in{pt::random_cov(rng, n), pt::random_mu(rng, n), 0.0};
            in.cap = 1.0 / n + (1.0 - 1.0 / n) * rng.uniform();
            return in;
        },
        [](const In& in, std::string& why) {
            Constraints c;
            c.long_only = true;
            c.hi.assign(in.mu.size(), in.cap);
            const Solution sols[2] = {min_variance(in.S, c), mean_variance(in.mu, in.S, 3.0, c)};
            for (const Solution& s : sols) {
                if (s.status != QpStatus::Solved || !(s.kkt < 1e-8)) {
                    why = "not solved, kkt " + std::to_string(s.kkt);
                    return false;
                }
                if (std::fabs(pt::sum(s.w) - 1.0) > 1e-9) {
                    why = "budget";
                    return false;
                }
                for (const double w : s.w) {
                    if (w < -1e-9 || w > in.cap + 1e-9) {
                        why = "bounds";
                        return false;
                    }
                }
            }
            return true;
        },
        [](const In& in) { return "n=" + std::to_string(in.mu.size()) + " cap=" + std::to_string(in.cap); });
}
