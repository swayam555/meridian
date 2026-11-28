// Signal strategy: training set, models, purged CV, and the strategy on a simulated market.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "meridian/alpha/signal_strategy.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/testing/soft.hpp"
#include "signal_util.hpp"

using namespace meridian;
using namespace sigtest;
namespace mt = meridian::testing;

namespace {
// A synthetic training set: label = sign(x0 + noise) when `signal`, else a fair coin independent of the features.
alpha::TrainingSet synthetic(int n, bool signal, std::uint64_t seed) {
    auto rng = core::make_stream(seed, 0, core::RngPurpose::TestData);
    alpha::TrainingSet t;
    t.X = numerics::Mat(n, alpha::kNumFeatures);
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < alpha::kNumFeatures; ++c) t.X(i, c) = rng.normal();
        const double s = signal ? t.X(i, 0) + 0.5 * rng.normal() : rng.normal();
        t.y.push_back(s > 0 ? 1.0 : 0.0);
        t.t.push_back(i);
        t.span.push_back({i, i + 5});
    }
    return t;
}
}  // namespace

TEST_CASE("signal: make_training_set keeps decisive rows with their spans and drops the tail") {
    alpha::FeatureSet fs;
    for (int t = 0; t < 400; ++t) {
        alpha::FeatureRow r;
        r.ofi = t;
        fs.rows.push_back(r);
        fs.end_ts.push_back((t + 1) * kSec);
        fs.mid.push_back(10000.0 + 5.0 * std::sin(0.2 * t));  // oscillation of +-5 ticks: barriers of 2 ticks are hit both ways
    }
    const auto ts = alpha::make_training_set(fs, 2.0, 10);
    REQUIRE(ts.X.rows > 100);
    CHECK(ts.X.cols == alpha::kNumFeatures);
    CHECK(ts.y.size() == static_cast<std::size_t>(ts.X.rows));
    CHECK(ts.span.size() == ts.y.size());
    double up = 0;
    for (std::size_t i = 0; i < ts.y.size(); ++i) {
        up += ts.y[i];
        CHECK(ts.X(static_cast<int>(i), 0) == static_cast<double>(ts.t[i]));  // row t's features
        CHECK(ts.span[i].start == ts.t[i]);
        CHECK(ts.span[i].end > ts.span[i].start);
        CHECK(ts.span[i].end <= ts.t[i] + 10);
        CHECK(ts.t[i] + 10 < 400);  // the last `horizon` rows are dropped
        // label check against the path: up iff the upper barrier is touched first
        const double base = fs.mid[static_cast<std::size_t>(ts.t[i])];
        double first = 0.0;
        for (std::int64_t j = ts.t[i] + 1; j <= ts.span[i].end; ++j) {
            const double d = fs.mid[static_cast<std::size_t>(j)] - base;
            if (std::fabs(d) >= 2.0 * 0.9999) { first = d > 0 ? 1.0 : 0.0; break; }  // barrier fraction uses the mean mid, so about 2 ticks
        }
        CHECK(ts.y[i] == first);
    }
    CHECK(up > 20);
    CHECK(up < static_cast<double>(ts.y.size()) - 20);
    CHECK_THROWS_AS((void)alpha::make_training_set(fs, 0.0, 10), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::make_training_set(fs, 2.0, 390), std::invalid_argument);
}

TEST_CASE("signal: all three models learn a planted signal and purged CV scores it; noise scores near 0.5") {
    const auto sig = synthetic(1500, true, 1), noise = synthetic(2500, false, 2);
    for (auto kind : {alpha::SignalConfig::Model::Logistic, alpha::SignalConfig::Model::Ridge, alpha::SignalConfig::Model::Gbt}) {
        alpha::SignalConfig c;
        c.model = kind;
        c.gbt.n_trees = 40, c.gbt.max_depth = 3, c.gbt.min_child = 20;
        const auto m = alpha::train_signal_model(sig, c);
        // edge has the right sign on clear cases
        alpha::FeatureRow hi, lo;
        hi.ofi = 2.0, lo.ofi = -2.0;
        CHECK(m->edge(hi) > 0.1);
        CHECK(m->edge(lo) < -0.1);
        const double auc = alpha::purged_cv_auc(sig, c, 5, 0.01);
        // the planted signal has AUC about 0.89 (x0 vs x0 + 0.5 z); 0.8 is a wide backstop for model fit quality
        CHECK(auc > 0.8);
        const double auc_noise = alpha::purged_cv_auc(noise, c, 5, 0.01);
        // sd of one fold's AUC with 500 test rows is about 0.029; the mean of 5 folds has sd 0.013; 4 sd = 0.052, take 0.06
        CHECK(std::fabs(auc_noise - 0.5) < 0.06);
        std::printf("model %d: purged-CV AUC signal %.3f noise %.3f\n", static_cast<int>(kind), auc, auc_noise);
    }
    // the trained model is a pure function of the data
    alpha::SignalConfig g;
    g.model = alpha::SignalConfig::Model::Gbt, g.gbt.n_trees = 30;
    CHECK(alpha::train_signal_model(sig, g)->gbt.model_hash() == alpha::train_signal_model(sig, g)->gbt.model_hash());
    // errors
    alpha::TrainingSet one_class = sig;
    for (double& v : one_class.y) v = 1.0;
    CHECK_THROWS_AS((void)alpha::train_signal_model(one_class, g), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::make_signal_strategy(g, 1, nullptr), std::invalid_argument);
}

TEST_CASE("signal strategy: trades on a planted rule, stays flat at the end, reconciles with the fills, is deterministic") {
    // Hand-made model: edge = 0.5 * 4 * imb, so |imb| > 0.5 trades at threshold 0.5. Standardiser is the identity.
    auto model = std::make_shared<alpha::SignalModel>();
    model->kind = alpha::SignalConfig::Model::Ridge;
    model->sd.mean.assign(alpha::kNumFeatures, 0.0), model->sd.sd.assign(alpha::kNumFeatures, 1.0);
    model->lin.w.assign(alpha::kNumFeatures, 0.0);
    model->lin.w[1] = 4.0;  // imb
    alpha::SignalConfig cfg;
    cfg.model = alpha::SignalConfig::Model::Ridge, cfg.threshold = 0.5, cfg.horizon_events = 5, cfg.size = 2, cfg.bucket = kSec;
    const Ts horizon = 900 * kSec;
    cfg.flatten_at = horizon - 30 * kSec;
    const auto r1 = run_signal(cfg, model, 7, horizon), r2 = run_signal(cfg, model, 7, horizon);
    std::printf("signal strategy: %zu fills, %lld orders, max pos %lld, final pnl %.1f\n", r1.fills.size(),
                static_cast<long long>(r1.orders_sent), static_cast<long long>(r1.max_abs_position), r1.final_pnl);
    CHECK(r1.orders_sent >= 10);
    CHECK(r1.fills.size() >= 10);
    CHECK(r1.max_abs_position <= 2);  // never above the configured size
    const auto b = replay(r1);
    CHECK(b.pos == 0);  // flat after the flatten time
    CHECK(qc::test::close(r1.final_pnl, static_cast<double>(b.cash) - 1e-6 * static_cast<double>(b.fees), 1e-6));
    CHECK(r1.hash == r2.hash);
    CHECK(r1.equity == r2.equity);
    // causality: a longer run with the same seed repeats the shorter run's fills exactly up to its end
    alpha::SignalConfig open = cfg;
    open.flatten_at = 0;
    const auto s = run_signal(open, model, 7, 400 * kSec), l = run_signal(open, model, 7, 800 * kSec);
    REQUIRE(s.fills.size() > 5);
    REQUIRE(l.fills.size() >= s.fills.size());
    std::size_t same = 0;
    while (same < s.fills.size() && s.fills[same].ts == l.fills[same].ts && s.fills[same].px == l.fills[same].px &&
           s.fills[same].qty == l.fills[same].qty && s.fills[same].side == l.fills[same].side)
        ++same;
    CHECK(same == s.fills.size());
    // a threshold nobody reaches means no trades
    alpha::SignalConfig never = cfg;
    never.threshold = 10.0;
    CHECK(run_signal(never, model, 7, 300 * kSec).fills.empty());
}
