// Stationary bootstrap: bitwise thread independence, unbiasedness and the block-length effect. Also the eval
// determinism row of TESTPLAN 5.2 (CI endpoints, PBO logits).
#include <qc/rng.hpp>
#include <qc/stats.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "meridian/eval/bootstrap.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/numerics/quantile.hpp"
#include "pbo_util.hpp"

using namespace meridian::eval;

namespace {
#ifdef MERIDIAN_TSAN
constexpr int kReps = 400;
#else
constexpr int kReps = 4000;
#endif

bool same_bits(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

// AR(1) with coefficient phi
std::vector<double> series(int n, double phi) {
    qc::RngStream rng(20250905, 0, 10);
    std::vector<double> x(static_cast<std::size_t>(n));
    double v = 0.0;
    for (double& e : x) {
        v = phi * v + rng.normal();
        e = 0.3 + v;
    }
    return x;
}

qc::RunningStats stats_of(const std::vector<double>& v) {
    qc::RunningStats s;
    for (const double x : v) s.add(x);
    return s;
}
}  // namespace

TEST_CASE("threads 1/4/16 are bitwise equal") {
    const auto x = series(500, 0.5);
    const auto a = stationary_bootstrap_means(x, 10.0, kReps, 12345, 1);
    const auto b = stationary_bootstrap_means(x, 10.0, kReps, 12345, 4);
    const auto c = stationary_bootstrap_means(x, 10.0, kReps, 12345, 16);
    REQUIRE(a.size() == static_cast<std::size_t>(kReps));
    CHECK(same_bits(a, b));
    CHECK(same_bits(a, c));
    for (const double p : {0.025, 0.975}) {  // percentile CI endpoints
        CHECK(meridian::numerics::quantile_type7(a, p) == meridian::numerics::quantile_type7(c, p));
    }
    CHECK_FALSE(same_bits(a, stationary_bootstrap_means(x, 10.0, kReps, 12346, 4)));
}

TEST_CASE("PBO logits are reproducible") {
    const auto m = evaltest::noise_matrix(5, 200, 10);
    CHECK(same_bits(pbo_cscv(m, 8).logits, pbo_cscv(m, 8).logits));
}

TEST_CASE("mean of bootstrap means matches the sample mean (stat)") {
    const auto x = series(500, 0.5);
    const double mean = stats_of(x).mean();
    for (const double block : {1.0, 10.0, 50.0}) {
        const auto s = stats_of(stationary_bootstrap_means(x, block, kReps, 7, 4));
        // The circular stationary bootstrap is exactly unbiased. 4 se (TESTPLAN 2.3; WP-09 says 3, looser wins).
        CHECK(std::fabs(s.mean() - mean) <= 4.0 * s.se());
    }
}

TEST_CASE("longer blocks widen the error for positively correlated data (stat)") {
    const auto x = series(2000, 0.7);
    const double sd1 = stats_of(stationary_bootstrap_means(x, 1.0, kReps, 9, 4)).stddev();
    const double sd30 = stats_of(stationary_bootstrap_means(x, 30.0, kReps, 9, 4)).stddev();
    const double iid = stats_of(x).stddev() / std::sqrt(2000.0);
    MESSAGE("sd(block 1) = ", sd1, ", sd(block 30) = ", sd30, ", iid theory = ", iid);
    // block 1 is the iid bootstrap: sd = s / sqrt(n) up to Monte Carlo error (10% is > 4 se even at 400 reps)
    CHECK(std::fabs(sd1 / iid - 1.0) < 0.15);
    // AR(0.7) long-run sd ratio is sqrt(1.7 / 0.3) = 2.4 asymptotically; 1.5 is a loose lower bound
    CHECK(sd30 > 1.5 * sd1);
}

TEST_CASE("edge cases") {
    const std::vector<double> c(10, 2.5), empty;
    for (const double v : stationary_bootstrap_means(c, 3.0, 20, 1, 4)) CHECK(v == 2.5);
    CHECK(stationary_bootstrap_means(c, 3.0, 0, 1, 4).empty());
    CHECK(stationary_bootstrap_means(c, 1e12, 5, 1, 0).size() == 5);
    CHECK_THROWS_AS((void)stationary_bootstrap_means(empty, 3.0, 5, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)stationary_bootstrap_means(c, 0.5, 5, 1, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)stationary_bootstrap_means(c, 3.0, -1, 1, 1), std::invalid_argument);
    // one long block = a circular shift of the whole sample: the mean is the sample mean
    const auto x = series(64, 0.0);
    for (const double v : stationary_bootstrap_means(x, 1e12, 5, 1, 1)) CHECK(std::fabs(v - stats_of(x).mean()) < 1e-12);
}
