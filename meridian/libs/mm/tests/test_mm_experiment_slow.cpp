// WP-16 headline experiment (H7): 20 seeds x {Symmetric, AS, GLFT} against the latent crowd, one simulated hour each
// after a 30 min burn-in. NO PASS/FAIL ON WHICH MODEL WINS.
//
// Pre-declared before the first run of this experiment (parameters are not changed afterwards; any other setting is a
// separate, labelled experiment, e.g. `mer_mm --sweep`):
//   market      LatentCrowd + NoiseTaker defaults, SimVenue, lognormal latency (entry 200 us, data 300 us, floor 100 us),
//               zero fees, seeds 1..20 (common random numbers across models), 1800 s burn-in, 3600 s strategy.
//   strategy    gamma 0.1 per tick, size 1 lot, max_inv 10 lots, horizon H = 60 s (Symmetric / AS), sigma EWMA half-life
//               300 s, requote 100 ms, min half-spread 1 tick.
//   A, k        estimated by the depth probe on calibration seeds 101-104 (3600 s each), not on the evaluation seeds.
//   hard        (1) mean over seeds of sd(q) for AS < for Symmetric (inventory control is the mechanism; if it fails the AS
//                   implementation or the estimators are wrong), (2) the whole batch is bit-identical on 4 and 16 threads.
//   soft        GLFT sd(q) < Symmetric; AS sd(q) <= 0.8 Symmetric; the sign of the AS - Symmetric PnL difference is printed
//               against the orderflow-lab A8 precedent (AS halves sd(q) but earns less: paired -15.4 +- 2.0). Matching or
//               not matching A8 is reported, never asserted.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <qc/stats.hpp>

#include "meridian/mm/grid_stats.hpp"
#include "meridian/mm/mm_experiment.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::mm;
using meridian::testing::soft_true;

namespace {
constexpr Ts kSec = 1'000'000'000;
#ifdef MERIDIAN_TSAN
// Under tsan the experiment is a short determinism / data-race run only; its numbers are not meaningful.
constexpr int kSeeds = 2;
constexpr Ts kBurn = 60 * kSec, kRun = 90 * kSec;
#else
constexpr int kSeeds = 20;
constexpr Ts kBurn = 1800 * kSec, kRun = 3600 * kSec;
#endif
const MmConfig::Model kModels[3] = {MmConfig::Model::Symmetric, MmConfig::Model::AvellanedaStoikov, MmConfig::Model::Glft};
const char* kNames[3] = {"symmetric", "as", "glft"};
}  // namespace

TEST_CASE("H7 experiment: 20 seeds x 3 models on the latent crowd, reported not tuned [S]") {
#ifdef MERIDIAN_TSAN
    Calibration cal;  // no calibration under tsan (too little data in a short run): fixed values, the numbers are not used
    cal.fit = {0.2, 0.6, 0.0, 0};
#else
    CalibrationSpec cs;  // seeds 101-104, 1800 s burn, 3600 s
    const Calibration cal = calibrate_intensity(cs, 4);
    CHECK(cal.fit.k > 0.0);
    CHECK(cal.fit.A > 0.0);
#endif
    MESSAGE("calibration: A = " << cal.fit.A << " /s per resting order, k = " << cal.fit.k << " /tick (se " << cal.fit.se_k << ")");

    std::vector<RunSpec> specs;
    for (int m = 0; m < 3; ++m)
        for (int s = 0; s < kSeeds; ++s) {
            RunSpec r;
            r.cfg.model = kModels[m], r.cfg.gamma = 0.1, r.cfg.max_inv = 10, r.cfg.size = 1, r.cfg.requote_ns = 100'000'000;
            r.cfg.sigma_est_halflife_s = 300.0, r.cfg.k = cal.fit.k, r.cfg.A = cal.fit.A, r.cfg.horizon_s = 60.0, r.cfg.sigma0 = 0.3;
            r.seed = static_cast<std::uint64_t>(1 + s), r.burn_ns = kBurn, r.run_ns = kRun;
            specs.push_back(r);
        }
    const std::vector<RunSummary> a = run_mm_batch(specs, 4);

    qc::RunningStats pnl[3], sdq[3], fills[3], absq[3], sharpe[3], mo1[3];
    std::FILE* csv = std::fopen("mer_mm_experiment_slow.csv", "w");
    if (csv) std::fprintf(csv, "model,seed,pnl,sd_q,mean_abs_q,fills,sharpe_per_min,markout_1s\n");
    for (int m = 0; m < 3; ++m)
        for (int s = 0; s < kSeeds; ++s) {
            const RunSummary& r = a[static_cast<std::size_t>(m * kSeeds + s)];
            std::vector<double> inc;
            for (std::size_t i = 1; i < r.equity.size(); ++i) inc.push_back(r.equity[i] - r.equity[i - 1]);
            const double sr = sharpe_stats(inc).sr;
            pnl[m].add(r.pnl), sdq[m].add(r.st.sd_q), fills[m].add(static_cast<double>(r.fills)), absq[m].add(r.st.mean_abs_q);
            sharpe[m].add(sr), mo1[m].add(r.st.markout_1s);
            CHECK(r.st.other_rejects == 0);
            CHECK(r.st.max_abs_q <= 10);
            if (csv)
                std::fprintf(csv, "%s,%d,%.9g,%.9g,%.9g,%lld,%.9g,%.9g\n", kNames[m], s + 1, r.pnl, r.st.sd_q, r.st.mean_abs_q,
                             static_cast<long long>(r.fills), sr, r.st.markout_1s);
        }
    if (csv) std::fclose(csv);
    for (int m = 0; m < 3; ++m)
        MESSAGE(std::string(kNames[m]) << ": PnL " << pnl[m].mean() << " +- " << pnl[m].se() << " ticks/h, sd(q) " << sdq[m].mean() << " +- " << sdq[m].se()
                          << ", mean|q| " << absq[m].mean() << ", fills " << fills[m].mean() << "/h, per-minute Sharpe "
                          << sharpe[m].mean() << ", markout 1s " << mo1[m].mean());
    for (int m = 1; m < 3; ++m) {
        qc::RunningStats dp, dq;
        for (int s = 0; s < kSeeds; ++s)
            dp.add(a[static_cast<std::size_t>(m * kSeeds + s)].pnl - a[static_cast<std::size_t>(s)].pnl),
                dq.add(a[static_cast<std::size_t>(m * kSeeds + s)].st.sd_q - a[static_cast<std::size_t>(s)].st.sd_q);
        MESSAGE(std::string(kNames[m]) << " - symmetric (paired): PnL " << dp.mean() << " +- " << dp.se() << " (orderflow-lab A8 for AS: -15.4 +- 2.0 [S]), sd(q) "
                          << dq.mean() << " +- " << dq.se() << ", sd(q) ratio " << sdq[m].mean() / sdq[0].mean());
    }

#ifndef MERIDIAN_TSAN
    // the one mechanism check
    CHECK(sdq[1].mean() < sdq[0].mean());
    // soft expectations, reported
    soft_true("soft_glft_sdq_below_symmetric", sdq[2].mean() < sdq[0].mean());
    soft_true("soft_as_sdq_at_most_0.8_symmetric", sdq[1].mean() <= 0.8 * sdq[0].mean());
    soft_true("soft_as_pnl_below_symmetric_as_in_A8", pnl[1].mean() < pnl[0].mean());
#endif

    // determinism: the same batch on 16 threads is bit-identical
    const std::vector<RunSummary> b = run_mm_batch(specs, 16);
    bool same = true;
    for (std::size_t i = 0; i < a.size(); ++i) same = same && a[i].hash == b[i].hash && a[i].pnl == b[i].pnl && a[i].st.sd_q == b[i].st.sd_q;
    CHECK(same);
}
