#include <qc/test.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>

#include <meridian/testing/prop.hpp>

#include "meridian/portfolio/risk_parity.hpp"
#include "test_util.hpp"

using meridian::portfolio::erc;
using pt::Mat;
using pt::Vec;

// max_i |RC_i - mean RC| / mean RC
static double rc_deviation(const Mat& S, const Vec& w) {
    const Vec sw = meridian::numerics::matvec(S, w);
    const double mean = meridian::numerics::dot(w, sw) / static_cast<double>(w.size());
    double worst = 0.0;
    for (std::size_t i = 0; i < w.size(); ++i) worst = std::max(worst, std::fabs(w[i] * sw[i] - mean) / mean);
    return worst;
}

TEST_CASE("two assets: w1/w2 = sigma2/sigma1 for any correlation") {
    for (const double rho : {-0.95, -0.5, 0.0, 0.3, 0.8, 0.99}) {
        Mat S(2, 2);
        S(0, 0) = 0.01;
        S(1, 1) = 0.09;
        S(0, 1) = S(1, 0) = rho * 0.1 * 0.3;
        const Vec w = erc(S);
        INFO("rho ", rho);
        REQUIRE(w.size() == 2);
        CHECK(std::fabs(w[0] / w[1] - 3.0) <= 1e-10);  // [H]
        CHECK(std::fabs(pt::sum(w) - 1.0) <= 1e-12);
    }
}

TEST_CASE("diagonal covariance: w proportional to 1/sigma") {
    const Vec vol{0.05, 0.1, 0.2, 0.4};
    Mat S(4, 4);
    for (int i = 0; i < 4; ++i) S(i, i) = vol[static_cast<std::size_t>(i)] * vol[static_cast<std::size_t>(i)];
    Vec ref(4);
    for (std::size_t i = 0; i < 4; ++i) ref[i] = 1.0 / vol[i];
    const double s = pt::sum(ref);
    for (double& v : ref) v /= s;
    pt::check_vec(erc(S), ref, 1e-10);  // [H]
}

TEST_CASE("five-asset market against a scipy root solve") {
    const Vec w = erc(pt::market_cov());
    // [H] scipy.optimize.root on S x - 1/(5x) = 0 in ln x (residual 6e-17), w = x / 1'x.
    pt::check_vec(w,
                  {0.352517375326084, 0.23339208180547957, 0.15134330729818554, 0.13607617625859514,
                   0.1266710593116557},
                  1e-10);
    CHECK(rc_deviation(pt::market_cov(), w) < 1e-10);  // [H]
}

TEST_CASE("P-17: equal risk contributions on random covariances") {
    meridian::testing::for_all<Mat>(
        "erc_equal_rc", 1206, 100, 40,
        [](qc::RngStream& rng, int size) { return pt::random_cov(rng, size); },
        [](const Mat& S, std::string& why) {
            const Vec w = erc(S);
            if (static_cast<int>(w.size()) != S.rows) {
                why = "not converged";
                return false;
            }
            const double dev = rc_deviation(S, w);
            why = "rc deviation " + std::to_string(dev);
            return dev < 1e-10 && std::fabs(pt::sum(w) - 1.0) <= 1e-12 &&
                   *std::min_element(w.begin(), w.end()) > 0.0;
        },
        [](const Mat& S) { return "n=" + std::to_string(S.rows); });
}

TEST_CASE("failure and argument checks") {
    Mat S = Mat::identity(2);
    S(0, 1) = S(1, 0) = -1.0;  // a riskless long-only combination: no solution
    CHECK(erc(S, 1e-12, 200).empty());
    S(0, 0) = 0.0;
    CHECK_THROWS_AS((void)erc(S), std::invalid_argument);
    CHECK_THROWS_AS((void)erc(Mat(0, 0)), std::invalid_argument);
    CHECK(erc(Mat::identity(1)) == Vec{1.0});
}
