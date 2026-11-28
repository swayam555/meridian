// Expected maximum Sharpe and the deflated Sharpe ratio. The table is research 03 section 2.8; its values were
// re-derived with Python's statistics.NormalDist before this test was written and reproduce to 3 decimals, so they
// are hard checks at abs 1e-3 (WP-09). The simulation-based ranges are soft.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

#include <meridian/testing/soft.hpp>

#include "meridian/eval/metrics.hpp"
#include "meridian/eval/sharpe.hpp"

using namespace meridian::eval;
using meridian::testing::soft_in;
using qc::test::close;

TEST_CASE("expected_max_sr [H]") {
    // closed form with gamma = 0.5772156649, 4 decimals given: abs 5e-4
    CHECK(close(expected_max_sr(1000, 1.0), 3.2551, 5e-4));
    // scales with the standard deviation (identity)
    CHECK(close(expected_max_sr(1000, 4.0), 2.0 * expected_max_sr(1000, 1.0), 1e-15, 1e-15));
    CHECK(expected_max_sr(1, 1.0) == 0.0);
    double prev = 0.0;
    for (const std::int64_t n : {2LL, 10LL, 100LL, 10000LL, 1000000000000LL}) {
        const double e = expected_max_sr(n, 1.0);
        CHECK(std::isfinite(e));
        CHECK(e > prev);
        prev = e;
    }
    CHECK_THROWS_AS((void)expected_max_sr(0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)expected_max_sr(10, -1.0), std::invalid_argument);
}

TEST_CASE("deflated Sharpe worked example [S -> H, reproduced]") {
    constexpr std::int64_t T = 1000, N = 1000;
    const double var = 1.0 / T;  // per-day variance of the trial Sharpes
    const double ann = std::sqrt(252.0);
    const double sr0 = expected_max_sr(N, var);
    CHECK(close(sr0, 0.10294, 1e-5));                  // 5 decimals given
    CHECK(close(annualise_sr(sr0, 252), 1.634, 1e-3));  // WP-09: abs 1e-3
    CHECK(close(dsr(2.0 / ann, T, 0.0, 3.0, N, var), 0.766, 1e-3));
    CHECK(close(dsr(2.5 / ann, T, 0.0, 3.0, N, var), 0.957, 1e-3));
    CHECK(close(dsr(1.6 / ann, T, 0.0, 3.0, N, var), 0.473, 1e-3));
    // item 4: the research simulation's numbers pushed through the formula (inputs are 4-decimal: abs 1e-3)
    CHECK(close(psr(0.0916, 0.0983, T, 0.0, 3.0), 0.416, 1e-3));
    CHECK(close(psr(0.0916, 0.0, T, 0.0, 3.0), 0.998, 1e-3));
    // one trial means no deflation
    CHECK(dsr(0.05, T, 0.0, 3.0, 1, var) == psr(0.05, 0.0, T, 0.0, 3.0));
}

TEST_CASE("best of 1000 noise strategies is deflated [S]") {
    constexpr int T = 1000, N = 1000;
    std::vector<double> r(T);
    double best_sr = -1e9, sum = 0.0, sum2 = 0.0;
    SrStats best{};
    for (int j = 0; j < N; ++j) {
        qc::RngStream rng(20250901, static_cast<std::uint64_t>(j), 10);
        for (double& v : r) v = rng.normal();
        const SrStats s = sharpe_stats(r);
        sum += s.sr;
        sum2 += s.sr * s.sr;
        if (s.sr > best_sr) {
            best_sr = s.sr;
            best = s;
        }
    }
    const double var = (sum2 - sum * sum / N) / (N - 1);
    const double d = dsr(best.sr, T, best.skew, best.kurt, N, var);
    const double p0 = psr(best.sr, 0.0, T, best.skew, best.kurt);
    soft_in("eval.noise_best_ann_sr", annualise_sr(best.sr, 252), 1.2, 2.0);
    soft_in("eval.noise_best_dsr", d, 0.2, 0.7);
    soft_in("eval.noise_best_psr_vs_0", p0, 0.99, 1.0);
    CHECK(d < p0);  // deflation can only lower the probability when sr0 > 0 (identity)
}
