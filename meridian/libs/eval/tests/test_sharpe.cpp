// Sharpe statistics, PSR and MinTRL: closed forms and hand-computed moments.
#include <qc/stats.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "meridian/eval/sharpe.hpp"

using namespace meridian::eval;
using qc::test::close;

TEST_CASE("sharpe_stats: hand-computed moments") {
    // x = {1,2,3,6}: mean 3, deviations {-2,-1,0,3}, sum d^2 = 14, d^3 = 18, d^4 = 98.
    const std::vector<double> x{1, 2, 3, 6};
    const SrStats s = sharpe_stats(x);
    CHECK(s.n == 4);
    CHECK(close(s.sr, 3.0 / std::sqrt(14.0 / 3.0), 1e-14));                    // exact; rounding only
    CHECK(close(s.skew, (18.0 / 4) / std::pow(14.0 / 4, 1.5), 1e-14));         // exact; rounding only
    CHECK(close(s.kurt, (98.0 / 4) / ((14.0 / 4) * (14.0 / 4)), 1e-14));       // non-excess
}

TEST_CASE("sharpe_stats: two-point series has skew 0, kurtosis 1") {
    const std::vector<double> x{-1, 1, -1, 1};
    const SrStats s = sharpe_stats(x);
    CHECK(s.sr == 0.0);
    CHECK(s.skew == 0.0);
    CHECK(s.kurt == 1.0);
}

TEST_CASE("sharpe_stats: constant series and bad input") {
    const std::vector<double> c(10, 0.1);  // the mean of ten 0.1s is not exactly 0.1
    const SrStats s = sharpe_stats(c);
    CHECK(s.sr == 0.0);
    CHECK(s.skew == 0.0);
    CHECK(s.kurt == 3.0);
    const std::vector<double> one{1.0};
    CHECK_THROWS_AS((void)sharpe_stats(one), std::invalid_argument);
    const std::vector<double> bad{1.0, std::numeric_limits<double>::quiet_NaN()};
    CHECK_THROWS_AS((void)sharpe_stats(bad), std::invalid_argument);
}

TEST_CASE("psr: closed form [H]") {
    // WP-09: normal returns at SR = SR0 give exactly one half (abs 1e-15).
    for (const double sr : {-0.3, 0.0, 0.05, 0.126, 1.0}) CHECK(close(psr(sr, sr, 1000, 0.0, 3.0), 0.5, 1e-15));
    // General value against the formula written out here with erfc.
    const double sr = 0.2, sr0 = 0.05, skew = -0.7, kurt = 6.0;
    const double z = (sr - sr0) * std::sqrt(249.0) / std::sqrt(1.0 - skew * sr + (kurt - 1.0) / 4.0 * sr * sr);
    CHECK(close(psr(sr, sr0, 250, skew, kurt), 0.5 * std::erfc(-z / std::sqrt(2.0)), 1e-15));
    // Negative skew and fat tails widen the error: PSR above benchmark falls.
    CHECK(psr(sr, sr0, 250, -0.7, 6.0) < psr(sr, sr0, 250, 0.0, 3.0));
    CHECK(std::isnan(psr(1.0, 0.0, 100, 3.0, 1.0)));  // 1 - 3 + 0 < 0
    CHECK_THROWS_AS((void)psr(0.1, 0.0, 1, 0.0, 3.0), std::invalid_argument);
}

TEST_CASE("min_trl: research value 684 days and consistency with psr") {
    const double sr = 1.0 / std::sqrt(252.0);
    const double n = min_trl(sr, 0.0, 0.0, 3.0, 0.95);
    // Research 03 section 2.8 item 6, reproduced independently (684.15): abs 0.5 matches the rounded integer.
    CHECK(close(n, 684.0, 0.5));
    // Identity: PSR with n = ceil(MinTRL) observations reaches the target, one fewer does not.
    const auto up = static_cast<std::int64_t>(std::ceil(n));
    CHECK(psr(sr, 0.0, up, 0.0, 3.0) >= 0.95);
    CHECK(psr(sr, 0.0, up - 1, 0.0, 3.0) < 0.95);
    CHECK(std::isinf(min_trl(0.1, 0.1, 0.0, 3.0)));
    CHECK(std::isinf(min_trl(0.05, 0.1, 0.0, 3.0)));
    CHECK(min_trl(0.1, 0.0, 0.0, 3.0, 0.5) == 1.0);
    CHECK_THROWS_AS((void)min_trl(0.1, 0.0, 0.0, 3.0, 0.4), std::invalid_argument);
    CHECK_THROWS_AS((void)min_trl(0.1, 0.0, 0.0, 3.0, 1.0), std::invalid_argument);
}
