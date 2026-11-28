// The whole research pipeline on simulated order flow: events -> features -> triple-barrier labels -> purged-CV GBT /
// logistic / ridge -> signal strategy backtests over a 12-config grid -> DSR and PBO. Hard checks are determinism (also
// across thread counts) and no look-ahead; performance is printed and written to CSV, never asserted.
#include <qc/csv.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "meridian/alpha/signal_strategy.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"
#include "signal_util.hpp"

using namespace meridian;
using namespace sigtest;

namespace {
#ifdef MERIDIAN_TSAN
constexpr Ts kTrainH = 600 * kSec, kTestH = 400 * kSec;  // tsan: reduced size (TESTPLAN 1)
#else
constexpr Ts kTrainH = 3600 * kSec, kTestH = 3600 * kSec;
#endif
constexpr int kConfigs = 12;
constexpr Ts kEquityDt = 10 * kSec;

struct Out {
    numerics::Mat perf;  // T x 12 per-sample equity increments
    std::vector<double> sr, final_pnl, cv_auc;
    std::vector<std::uint64_t> run_hash, model_hash;
    std::vector<std::size_t> fills;
    double pbo = 0.0, dsr = 0.0, var_sr = 0.0;
    int best = 0;
    std::size_t train_rows = 0;
};

alpha::SignalConfig config_of(int i) {
    static const double thr[4] = {0.02, 0.05, 0.08, 0.12};
    alpha::SignalConfig c;
    c.model = i / 4 == 0 ? alpha::SignalConfig::Model::Logistic : i / 4 == 1 ? alpha::SignalConfig::Model::Ridge : alpha::SignalConfig::Model::Gbt;
    c.threshold = thr[i % 4], c.horizon_events = 10, c.size = 1, c.bucket = kSec;
    c.gbt.n_trees = 60, c.gbt.max_depth = 3, c.gbt.min_child = 30, c.gbt.eta = 0.1;
    return c;
}

Out pipeline(unsigned threads) {
    Out o;
    const Captured train = capture(101, kTrainH);
    const auto fs = alpha::build_feature_set(train.events, train.spec, kSec);
    // barrier = one standard deviation of the 10-row mid change, at least one tick
    double ss = 0.0;
    const int h = 10;
    for (std::size_t t = static_cast<std::size_t>(h); t < fs.mid.size(); ++t) ss += std::pow(fs.mid[t] - fs.mid[t - h], 2);
    const double barrier = std::max(1.0, std::sqrt(ss / static_cast<double>(fs.mid.size() - h)));
    const auto ts = alpha::make_training_set(fs, barrier, h);
    o.train_rows = static_cast<std::size_t>(ts.X.rows);

    std::shared_ptr<const alpha::SignalModel> models[3];
    for (int m = 0; m < 3; ++m) {
        const alpha::SignalConfig c = config_of(4 * m);
        models[m] = alpha::train_signal_model(ts, c);
        o.cv_auc.push_back(alpha::purged_cv_auc(ts, c, 5, 0.01));
    }
    const auto results = backtest::sweep(kConfigs, threads, [&](std::int64_t i) {
        return run_signal(config_of(static_cast<int>(i)), models[i / 4], 202, kTestH, kEquityDt);
    });
    const std::size_t T = results[0].equity.size() - 1;
    o.perf = numerics::Mat(static_cast<int>(T), kConfigs);
    for (int i = 0; i < kConfigs; ++i) {
        const auto& r = results[static_cast<std::size_t>(i)];
        for (std::size_t t = 0; t < T; ++t) o.perf(static_cast<int>(t), i) = r.equity[t + 1].second - r.equity[t].second;
        o.run_hash.push_back(r.hash), o.fills.push_back(r.fills.size()), o.final_pnl.push_back(r.final_pnl);
        o.model_hash.push_back(i / 4 == 2 ? models[2]->gbt.model_hash() : 0);
        std::vector<double> col(T);
        for (std::size_t t = 0; t < T; ++t) col[t] = o.perf(static_cast<int>(t), i);
        o.sr.push_back(eval::sharpe_stats(col).sr);
    }
    double mean = 0.0;
    for (double s : o.sr) mean += s;
    mean /= kConfigs;
    for (double s : o.sr) o.var_sr += (s - mean) * (s - mean) / (kConfigs - 1);
    o.best = static_cast<int>(std::max_element(o.sr.begin(), o.sr.end()) - o.sr.begin());
    std::vector<double> col(T);
    for (std::size_t t = 0; t < T; ++t) col[t] = o.perf(static_cast<int>(t), o.best);
    const auto st = eval::sharpe_stats(col);
    o.dsr = eval::dsr(st.sr, st.n, st.skew, st.kurt, kConfigs, o.var_sr);
    o.pbo = eval::pbo_cscv(o.perf, 10).pbo;
    return o;
}
}  // namespace

TEST_CASE("signal pipeline (slow, parallel): deterministic across runs and thread counts; results written to CSV") {
    const Out a = pipeline(4);
    const Out b = pipeline(1), c = pipeline(16);
    REQUIRE(a.train_rows > 100);
    // bit-identical matrices and fingerprints for threads 1, 4, 16
    for (const Out* x : {&b, &c}) {
        CHECK(std::memcmp(a.perf.a.data(), x->perf.a.data(), a.perf.a.size() * sizeof(double)) == 0);
        CHECK(a.run_hash == x->run_hash);
        CHECK(a.model_hash == x->model_hash);
        CHECK(a.fills == x->fills);
        CHECK(a.pbo == x->pbo);
        CHECK(a.dsr == x->dsr);
        CHECK(a.cv_auc == x->cv_auc);
    }
    CHECK(a.model_hash[8] != 0);  // the GBT hash is a real fingerprint
    std::size_t traded = 0;
    for (std::size_t f : a.fills) traded += f > 0;
    CHECK(traded >= 6);  // the lowest thresholds trade; the 0.12 ones may not

    // performance: printed, never asserted
    std::printf("pipeline: %zu training rows; purged-CV AUC logistic %.3f ridge %.3f gbt %.3f\n", a.train_rows, a.cv_auc[0], a.cv_auc[1], a.cv_auc[2]);
    qc::CsvWriter csv("alpha_signal_pipeline.csv", {"config", "model", "threshold", "sharpe_per_sample", "final_pnl", "fills", "cv_auc"});
    const char* names[3] = {"logistic", "ridge", "gbt"};
    for (int i = 0; i < kConfigs; ++i) {
        csv.row({static_cast<std::int64_t>(i), std::string(names[i / 4]), config_of(i).threshold, a.sr[static_cast<std::size_t>(i)],
                 a.final_pnl[static_cast<std::size_t>(i)], static_cast<std::int64_t>(a.fills[static_cast<std::size_t>(i)]),
                 a.cv_auc[static_cast<std::size_t>(i / 4)]});
        std::printf("  config %2d %-8s thr %.2f  SR/sample %+.4f  pnl %+9.1f  fills %zu\n", i, names[i / 4], config_of(i).threshold,
                    a.sr[static_cast<std::size_t>(i)], a.final_pnl[static_cast<std::size_t>(i)], a.fills[static_cast<std::size_t>(i)]);
    }
    std::printf("  best config %d: DSR %.3f (12 trials, var(SR) %.2e), PBO %.3f\n", a.best, a.dsr, a.var_sr, a.pbo);
    CHECK(std::isfinite(a.dsr));
    CHECK(a.dsr >= 0.0);
    CHECK(a.dsr <= 1.0);
    CHECK(std::isfinite(a.pbo));
    CHECK(a.pbo >= 0.0);
    CHECK(a.pbo <= 1.0);
}

TEST_CASE("signal pipeline (slow): features at row t use only events up to t, on the pipeline's own training market") {
    const Captured train = capture(101, kTrainH);
    const Ts B = (kTrainH / kSec / 2) * kSec;
    std::vector<ex::Event> prefix, perturbed;
    auto rng = core::make_stream(77, 0, core::RngPurpose::TestData);
    for (const auto& e : train.events) {
        if (e.ts < B) {
            prefix.push_back(e), perturbed.push_back(e);
        } else {
            ex::Event m = e;
            if (rng.uniform_int(0, 3) == 0) continue;           // drop a quarter of the future events
            if (rng.uniform_int(0, 3) == 0 && m.px != kNoPx) m.px += rng.uniform_int(-30, 30);  // kNoPx: market orders
            if (rng.uniform_int(0, 3) == 0) m.qty += rng.uniform_int(1, 40), m.leaves += 1;
            perturbed.push_back(m);
        }
    }
    const auto a = alpha::build_feature_set(prefix, train.spec, kSec), b = alpha::build_feature_set(perturbed, train.spec, kSec);
    const auto full = alpha::build_feature_set(train.events, train.spec, kSec);
    REQUIRE(a.rows.size() > 100);
    for (std::size_t i = 0; i < a.rows.size(); ++i) {
        CHECK(std::memcmp(&a.rows[i], &b.rows[i], sizeof(alpha::FeatureRow)) == 0);
        CHECK(std::memcmp(&a.rows[i], &full.rows[i], sizeof(alpha::FeatureRow)) == 0);
    }
}
