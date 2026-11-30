// DSR / PBO helpers of mm (local copies of the eval formulas, see grid_stats.hpp). The oracles are the ones eval's own
// test_dsr uses (research 03 section 2.8, re-derived independently there): expected max Sharpe 3.2551 for 1000 trials of
// unit variance (4 decimals given: abs 5e-4), sr0 = 0.10294 (5 decimals: abs 1e-5), DSR 0.766 / 0.957 / 0.473 (abs 1e-3).
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/mm/grid_stats.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::mm;
using meridian::testing::soft_in;
using qc::test::close;

TEST_CASE("expected_max_sr and DSR worked example [H, reproduced]") {
    CHECK(close(expected_max_sr(1000, 1.0), 3.2551, 5e-4));
    CHECK(close(expected_max_sr(1000, 4.0), 2.0 * expected_max_sr(1000, 1.0), 1e-15, 1e-15));
    CHECK(expected_max_sr(1, 1.0) == 0.0);
    constexpr std::int64_t T = 1000, N = 1000;
    const double var = 1.0 / T, ann = std::sqrt(252.0);
    CHECK(close(expected_max_sr(N, var), 0.10294, 1e-5));
    CHECK(close(dsr(2.0 / ann, T, 0.0, 3.0, N, var), 0.766, 1e-3));
    CHECK(close(dsr(2.5 / ann, T, 0.0, 3.0, N, var), 0.957, 1e-3));
    CHECK(close(dsr(1.6 / ann, T, 0.0, 3.0, N, var), 0.473, 1e-3));
    CHECK(close(psr(0.0916, 0.0983, T, 0.0, 3.0), 0.416, 1e-3));
    CHECK(dsr(0.05, T, 0.0, 3.0, 1, var) == psr(0.05, 0.0, T, 0.0, 3.0));
    CHECK(close(psr(0.1, 0.1, 500, 0.0, 3.0), 0.5, 1e-15));  // sr = sr0 gives Phi(0)
    CHECK_THROWS_AS((void)expected_max_sr(0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)expected_max_sr(5, -1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)psr(0.1, 0.0, 1, 0.0, 3.0), std::invalid_argument);
}

TEST_CASE("sharpe_stats: moments of a known series [H]") {
    const std::vector<double> x{1, 2, 3, 4, 10};
    const SharpeStats s = sharpe_stats(x);
    // mean 4, sample var 12.5, population m2 = 10, m3 = (-27 - 8 - 1 + 0 + 216)/5 = 36, m4 = (81 + 16 + 1 + 0 + 1296)/5 = 278.8
    CHECK(close(s.sr, 4.0 / std::sqrt(12.5), 1e-14));
    CHECK(close(s.skew, 36.0 / std::pow(10.0, 1.5), 1e-14));
    CHECK(close(s.kurt, 278.8 / 100.0, 1e-14));
    CHECK(s.n == 5);
    const SharpeStats c = sharpe_stats(std::vector<double>{2, 2, 2});
    CHECK(c.sr == 0.0);
    CHECK(c.kurt == 3.0);
    CHECK_THROWS_AS((void)sharpe_stats(std::vector<double>{1.0}), std::invalid_argument);
}

TEST_CASE("pbo_cscv: identical columns give 1, a dominant column gives 0 [H]") {
    auto rng = core::make_stream(5150, 0, core::RngPurpose::TestData);
    std::vector<double> base(160);
    for (double& v : base) v = rng.normal();
    const PboOut same = pbo_cscv({base, base, base}, 8);
    CHECK(same.splits == 70);  // C(8, 4)
    CHECK(same.pbo == 1.0);
    std::vector<std::vector<double>> cols(6, std::vector<double>(160));
    for (std::size_t j = 0; j < cols.size(); ++j)
        for (std::size_t i = 0; i < 160; ++i) cols[j][i] = (j == 3 ? 1.0 + 0.01 * rng.normal() : rng.normal());
    const PboOut dom = pbo_cscv(cols, 8);
    CHECK(dom.pbo == 0.0);
    CHECK(dom.prob_loss == 0.0);
    CHECK_THROWS_AS((void)pbo_cscv({base}, 8), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv({base, base}, 7), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv({base, base}, 100), std::invalid_argument);
}

TEST_CASE("pbo_cscv on pure noise is near one half on average [S]") {
    double sum = 0;
    const int reps = 20;
    for (int r = 0; r < reps; ++r) {
        auto rng = core::make_stream(5151, static_cast<std::uint64_t>(r), core::RngPurpose::TestData);
        std::vector<std::vector<double>> cols(10, std::vector<double>(400));
        for (auto& c : cols)
            for (double& v : c) v = rng.normal();
        sum += pbo_cscv(cols, 8).pbo;
    }
    soft_in("soft_pbo_noise_mean", sum / reps, 0.30, 0.70);
}
