// CSCV mechanics, a brute-force differential check, and the real-edge case.
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include <meridian/testing/soft.hpp>

#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"
#include "pbo_util.hpp"

using namespace meridian::eval;
using evaltest::noise_matrix;
using meridian::numerics::Mat;
using qc::test::close;

TEST_CASE("CSCV mechanics: combination count and argument checks") {
    const Mat m = noise_matrix(1, 64, 5);
    CHECK(pbo_cscv(m, 2).logits.size() == 2);
    CHECK(pbo_cscv(m, 4).logits.size() == 6);
    CHECK(pbo_cscv(m, 16).logits.size() == 12870);
    CHECK_THROWS_AS((void)pbo_cscv(m, 3), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv(m, 0), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv(m, 22), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv(noise_matrix(1, 64, 1), 4), std::invalid_argument);
    CHECK_THROWS_AS((void)pbo_cscv(noise_matrix(1, 7, 3), 4), std::invalid_argument);
    Mat bad = noise_matrix(1, 64, 3);
    bad(10, 1) = std::numeric_limits<double>::infinity();
    CHECK_THROWS_AS((void)pbo_cscv(bad, 4), std::invalid_argument);
}

TEST_CASE("CSCV against a brute-force oracle (uneven blocks)") {
    constexpr int T = 43, N = 7, S = 4;
    const Mat m = noise_matrix(7, T, N);
    const PboResult res = pbo_cscv(m, S);
    std::vector<double> logits;
    int overfit = 0, losses = 0;
    std::vector<double> xs, ys;
    // all 2-of-4 block sets in lexicographic order
    for (int a = 0; a < S; ++a) {
        for (int b = a + 1; b < S; ++b) {
            std::vector<double> is(N), oos(N);
            for (int j = 0; j < N; ++j) {
                std::vector<double> in, out;
                for (int blk = 0; blk < S; ++blk) {
                    for (int t = T * blk / S; t < T * (blk + 1) / S; ++t) (blk == a || blk == b ? in : out).push_back(m(t, j));
                }
                is[static_cast<std::size_t>(j)] = sharpe_stats(in).sr;
                oos[static_cast<std::size_t>(j)] = sharpe_stats(out).sr;
            }
            const auto best = static_cast<std::size_t>(std::max_element(is.begin(), is.end()) - is.begin());
            int rank = 0;
            for (const double v : oos) rank += v <= oos[best] ? 1 : 0;
            const double w = rank / (N + 1.0);
            logits.push_back(std::log(w / (1 - w)));
            overfit += logits.back() <= 0 ? 1 : 0;
            losses += oos[best] < 0 ? 1 : 0;
            xs.push_back(is[best]);
            ys.push_back(oos[best]);
        }
    }
    REQUIRE(res.logits.size() == logits.size());
    for (std::size_t i = 0; i < logits.size(); ++i) CHECK(close(res.logits[i], logits[i], 1e-15));
    CHECK(res.pbo == overfit / 6.0);
    CHECK(res.prob_loss == losses / 6.0);
    double mx = 0, my = 0, sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        mx += xs[i] / 6;
        my += ys[i] / 6;
    }
    for (std::size_t i = 0; i < xs.size(); ++i) {
        sxx += (xs[i] - mx) * (xs[i] - mx);
        sxy += (xs[i] - mx) * (ys[i] - my);
    }
    CHECK(close(res.perf_degradation_slope, sxy / sxx, 1e-10, 1e-10));  // two summation orders
}

TEST_CASE("degenerate inputs: identical and flat strategies") {
    Mat same(32, 3);
    const Mat base = noise_matrix(3, 32, 1);
    for (int t = 0; t < 32; ++t) {
        for (int j = 0; j < 3; ++j) same(t, j) = base(t, 0);
    }
    const PboResult r = pbo_cscv(same, 4);
    for (const double l : r.logits) CHECK(l == 0.0);  // all tied: average rank is the median
    CHECK(r.pbo == 1.0);                              // logit <= 0 counts as overfit
    Mat flat(32, 3);
    for (double& v : flat.a) v = 0.1;
    const PboResult f = pbo_cscv(flat, 4);
    CHECK(f.pbo == 1.0);
    CHECK(f.prob_loss == 0.0);
    CHECK(std::isnan(f.perf_degradation_slope));
}

TEST_CASE("PBO with a real edge is small [H]") {
    // one of 50 strategies has +0.2 sd/period drift over T = 1000: about 6 sd over T/2
    const PboResult r = pbo_cscv(noise_matrix(20250902, 1000, 50, 0.2), 16);
    MESSAGE("pbo with edge = ", r.pbo, ", prob_loss = ", r.prob_loss);
    CHECK(r.pbo < 0.1);
}

TEST_CASE("PBO with one annual-SR 1.5 strategy among 5 noise ones [S, research K]") {
    // A single draw is very noisy (see LIMITS.md), so the soft figure is the mean over 20 seeds.
    const double edge = 1.5 / std::sqrt(252.0);
    double sum = 0.0;
    for (std::uint64_t s = 0; s < 20; ++s) sum += pbo_cscv(noise_matrix(20250903 + s, 1000, 6, edge), 16).pbo;
    meridian::testing::soft_in("eval.pbo_sr15_among_5_noise_mean20", sum / 20, 0.0, 0.2);
}
