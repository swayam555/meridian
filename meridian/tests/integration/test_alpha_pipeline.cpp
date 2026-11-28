// I-7: a cointegrated pair (spread half-life 5 days, n = 2000) among 8 independent random walks -> Engle-Granger and
// Johansen screening -> OU fit -> Kalman hedge; then the pairs strategy over a 3x3x3 grid on the simulated pair market
// via backtest::sweep -> DSR and PBO. Deterministic across thread counts.
#include <unistd.h>

#include <cmath>

#include "itest.hpp"
#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/kalman.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/alpha/pairs.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;

std::vector<bt::BacktestResult> grid(unsigned threads) {
    return bt::sweep(27, threads, [](std::int64_t i) {
        alpha::PairSimConfig sc;
        sc.seed = 3, sc.horizon = 600 * kSec;
        alpha::PairMarket m(sc);
        alpha::PairsConfig pc;
        const double entry[3] = {1.5, 2.0, 2.5}, exit[3] = {0.0, 0.5, 1.0}, delta[3] = {1e-5, 1e-4, 1e-3};
        pc.entry_z = entry[i / 9], pc.exit_z = exit[(i / 3) % 3], pc.kalman_delta = delta[i % 3];
        pc.flatten_at = sc.horizon - 60 * kSec;
        alpha::PairsStrategy strat(pc);
        const auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
        bt::RunConfig rc;
        rc.seed = 3, rc.start = 5 * kSec, rc.end = sc.horizon, rc.equity_sample_ns = 10 * kSec;
        return bt::run_sim_multi(rc, m.sims(), m.engine(), {sc.sym_y, sc.sym_x}, strat, *lat);
    });
}
}  // namespace

TEST_CASE("I-7: screening, OU, Kalman, parameter grid, DSR and PBO") {
    constexpr int n = 2000, kNoise = 8;
    auto rng = core::make_stream(20261128, 0, core::RngPurpose::TestData);
    std::vector<std::vector<double>> s(2 + kNoise, std::vector<double>(n));
    const auto spread = alpha::ou_simulate(std::log(2.0) / 5.0, 0.0, 1.0, 1.0, n, rng);
    double common = 100.0;
    for (int t = 0; t < n; ++t) {
        common += rng.normal();
        s[0][t] = common;
        s[1][t] = 1.5 * common + 10.0 + spread[t];
    }
    for (int j = 2; j < 2 + kNoise; ++j) {
        double v = 100.0;
        for (int t = 0; t < n; ++t) s[j][t] = v += rng.normal();
    }
    const auto eg = alpha::engle_granger(s[1], s[0]);
    CHECK(eg.resid_adf.stat < -3.34);  // hard: half-life 5 days at n = 2000 is far below the 5% critical value
    numerics::Mat Y(n, 2);
    for (int t = 0; t < n; ++t) Y(t, 0) = s[1][t], Y(t, 1) = s[0][t];
    CHECK(alpha::johansen(Y, 1, alpha::Trend::Const).rank5 >= 1);
    int noise_pairs = 0, flagged = 0;
    for (int a = 0; a < 2 + kNoise; ++a)
        for (int b = a + 1; b < 2 + kNoise; ++b) {
            if (a == 0 && b == 1) continue;
            const auto r = alpha::engle_granger(s[a], s[b]);
            ++noise_pairs, flagged += r.resid_adf.stat < r.crit5;
        }
    MESSAGE("EG on the true pair " << eg.resid_adf.stat << "; other pairs flagged " << flagged << "/" << noise_pairs);
    meridian::testing::soft_in("soft_I7_noise_pair_rate", static_cast<double>(flagged) / noise_pairs, 0.0, 0.10);
    const auto ou = alpha::ou_fit(eg.resid, 1.0);
    REQUIRE(ou.ok);
    meridian::testing::soft_in("soft_I7_half_life_days", ou.half_life, 4.0, 6.0);
    alpha::KalmanHedge kf(1e-5, 1.0);
    for (int t = 0; t < n; ++t) kf.update(s[1][t], s[0][t]);
    CHECK(std::isfinite(kf.beta()));
    meridian::testing::soft_in("soft_I7_kalman_beta", kf.beta(), 1.4, 1.6);

    const auto one = grid(1), four = grid(4);
    REQUIRE(one.size() == 27);
    const int T = static_cast<int>(one[0].equity.size()) - 1;
    numerics::Mat perf(T, 27);
    std::vector<double> sr;
    core::StateHasher h;
    eval::SrStats best{-1e300, 0, 3, T};
    double mean = 0.0, var = 0.0;
    for (int i = 0; i < 27; ++i) {
        CHECK(one[i].hash == four[i].hash);
        h.u64(one[i].hash);
        std::vector<double> col(T);
        for (int t = 0; t < T; ++t) col[t] = perf(t, i) = one[i].equity[t + 1].second - one[i].equity[t].second;
        const auto st = eval::sharpe_stats(col);
        sr.push_back(st.sr);
        if (st.sr > best.sr) best = st;
    }
    for (double v : sr) mean += v / 27.0;
    for (double v : sr) var += (v - mean) * (v - mean) / 26.0;
    const double dsr = eval::dsr(best.sr, best.n, best.skew, best.kurt, 27, var), pbo = eval::pbo_cscv(perf, 10).pbo;
    CHECK(std::isfinite(dsr));
    CHECK(std::isfinite(pbo));
    MESSAGE("one seed (not a headline): DSR " << dsr << " PBO " << pbo);
    h.f64(dsr), h.f64(pbo), h.f64(eg.resid_adf.stat);
    itest::write_digests("I-7", {{"pipeline", h.digest()}});
}
