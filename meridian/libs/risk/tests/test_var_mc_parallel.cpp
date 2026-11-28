// Monte Carlo VaR: thread-count independence (bitwise) and agreement with the normal closed form.
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>
#include <cstring>
#include <numbers>

#include "meridian/risk/var.hpp"

using namespace meridian::risk;
using meridian::numerics::Mat;
using meridian::numerics::Vec;

namespace {
bool same(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }
Mat cov3() {
    Mat c(3, 3);
    const double s[3] = {0.010, 0.015, 0.020};
    const double rho[3][3] = {{1, 0.3, -0.2}, {0.3, 1, 0.5}, {-0.2, 0.5, 1}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) c(i, j) = rho[i][j] * s[i] * s[j];
    return c;
}
}  // namespace

TEST_CASE("MC VaR/ES are bit-identical for threads 1, 4, 16") {
    const Vec w = {0.5, 0.3, 0.2}, mu = {0.0004, 0.0002, 0.0003};
    const auto ref = monte_carlo(w, mu, cov3(), 0.99, 300000, 77, 1);
    for (const unsigned t : {4u, 16u}) {
        const auto r = monte_carlo(w, mu, cov3(), 0.99, 300000, 77, t);
        CHECK(same(r.var, ref.var));
        CHECK(same(r.es, ref.es));
    }
    CHECK_FALSE(same(monte_carlo(w, mu, cov3(), 0.99, 300000, 78, 4).var, ref.var));
    CHECK(same(monte_carlo(w, mu, cov3(), 0.99, 300000, 77, 4).var, ref.var));
    CHECK(same(monte_carlo(w, mu, cov3(), 0.99, 1001, 5, 16).es, monte_carlo(w, mu, cov3(), 0.99, 1001, 5, 1).es));  // partial block
}

TEST_CASE("MC VaR matches normal_param for w'Sigma w within 3 standard errors (stat)") {
    const Vec w = {0.5, 0.3, 0.2}, mu = {0.0004, 0.0002, 0.0003};
    const Mat C = cov3();
    double var = 0.0, m = 0.0;
    for (int i = 0; i < 3; ++i) {
        m += w[static_cast<std::size_t>(i)] * mu[static_cast<std::size_t>(i)];
        for (int j = 0; j < 3; ++j) var += w[static_cast<std::size_t>(i)] * C(i, j) * w[static_cast<std::size_t>(j)];
    }
    const double sd = std::sqrt(var);
    constexpr int n = 400000;
    constexpr double c = 0.99, z = 2.326347874;
    const auto want = normal_param(m, sd, c);
    const auto got = monte_carlo(w, mu, C, c, n, 4301, 4);
    // se of a sample quantile: sqrt(c (1-c) / n) / f(q), f = density of the loss at the quantile
    const double dens = std::exp(-0.5 * z * z) / (std::sqrt(2.0 * std::numbers::pi) * sd);
    const double se = std::sqrt(c * (1.0 - c) / n) / dens;
    CHECK(std::fabs(got.var - want.var) <= 3.0 * se);
    MESSAGE("VaR got " << got.var << " want " << want.var << " se " << se << "; ES got " << got.es << " want " << want.es);
    meridian::testing::soft_near("mc_es_vs_normal", got.es, want.es, 0.0, 0.03);
}

TEST_CASE("MC input validation") {
    const Vec w = {1.0, 0.0}, mu = {0.0, 0.0};
    Mat bad(2, 2);
    bad(0, 0) = 1.0;
    bad(1, 1) = -1.0;
    CHECK_THROWS_AS((void)monte_carlo(w, mu, bad, 0.99, 100, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)monte_carlo(w, {0.0}, Mat::identity(2), 0.99, 100, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)monte_carlo(w, mu, Mat::identity(2), 0.99, 1, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)monte_carlo(w, mu, Mat::identity(3), 0.99, 100, 1, 1), std::invalid_argument);
}
