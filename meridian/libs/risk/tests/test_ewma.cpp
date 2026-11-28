// EWMA: exact identity against the closed-form sum.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/risk/garch.hpp"

using namespace meridian::risk;

TEST_CASE("EWMA equals the closed-form sum for 100 points [H]") {
    qc::RngStream rng(4101, 0, 10);
    std::vector<double> r(100);
    for (double& x : r) x = 0.01 * rng.normal();
    for (const double lam : {0.94, 0.97, 0.5}) {
        const double v0 = 1.7e-4;
        const auto v = ewma_var(r, lam, v0);
        REQUIRE(v.size() == r.size());
        for (std::size_t t = 0; t < r.size(); ++t) {
            // v_t = lam^t v0 + (1-lam) sum_{k<t} lam^{t-1-k} r_k^2
            double closed = std::pow(lam, static_cast<double>(t)) * v0;
            for (std::size_t k = 0; k < t; ++k) closed += (1.0 - lam) * std::pow(lam, static_cast<double>(t - 1 - k)) * r[k] * r[k];
            CHECK(qc::test::close(v[t], closed, 1e-14));  // both sides are O(1e-4); 1e-14 is 1e-10 relative
        }
    }
}

TEST_CASE("EWMA limits") {
    std::vector<double> r = {0.1, -0.2, 0.3, 0.05};
    const auto one = ewma_var(r, 1.0, 0.04);
    for (const double v : one) CHECK(v == 0.04);  // lambda = 1: variance never moves
    const auto zero = ewma_var(r, 0.0, 0.04);
    CHECK(zero[0] == 0.04);
    for (std::size_t t = 1; t < r.size(); ++t) CHECK(zero[t] == r[t - 1] * r[t - 1]);
    CHECK(ewma_var({}, 0.9, 1.0).empty());
    CHECK_THROWS_AS((void)ewma_var(r, 1.1, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)ewma_var(r, 0.9, -1.0), std::invalid_argument);
}

TEST_CASE("EWMA of constant squared returns converges to that constant") {
    std::vector<double> r(2000, 0.02);
    const auto v = ewma_var(r, 0.94, 1e-2);
    CHECK(qc::test::close(v.back(), 4e-4, 1e-12));
}
