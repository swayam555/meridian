// ML signal pipeline (ARCHITECTURE 6.13): features -> triple-barrier labels -> model -> a strategy that trades the
// model's edge. Everything here runs on simulated order flow; no result claims real-market alpha.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "meridian/alpha/features.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/eval/cv.hpp"
#include "meridian/ml/gbt.hpp"
#include "meridian/ml/linear.hpp"

namespace meridian::alpha {

struct SignalConfig {
    enum class Model { Logistic, Ridge, Gbt } model = Model::Logistic;
    int horizon_events = 10;      // label horizon AND holding period, in feature rows (buckets)
    double threshold = 0.05;      // trade when |edge| > threshold; edge = P(up) - 1/2 (Logistic, Gbt) or yhat / 2 (Ridge)
    Qty size = 1;                 // lots held while a signal is on
    ml::GbtConfig gbt;            // loss is forced to Logistic
    double l2 = 1.0;              // logistic penalty
    double ridge_lambda = 1.0;
    Ts bucket = 1'000'000'000;    // feature bucket, ns
    Ts flatten_at = 0;            // > 0: from this strategy time on, close and stay flat
};

// Trained model plus the preprocessing it needs. Immutable once built.
struct SignalModel {
    SignalConfig::Model kind = SignalConfig::Model::Logistic;
    ml::Standardizer sd;
    ml::LinearModel lin;
    ml::Gbt gbt;
    // The edge defined above. Uses only the row's own features.
    [[nodiscard]] double edge(const FeatureRow&) const;
};

// Labelled rows: row i of X is the feature row `t[i]`; label[i] in {-1, +1} (vertical-barrier rows are dropped, and so
// are the last `horizon` rows whose window runs past the data); span[i] is the label's observation interval in feature
// rows, ready for eval::purged_kfold.
struct TrainingSet {
    numerics::Mat X;
    numerics::Vec y;  // 1 = upper barrier first, 0 = lower
    std::vector<std::int64_t> t;
    std::vector<eval::Interval> span;
};
// barrier_ticks: half-width of the barriers in ticks of mid. Throws std::invalid_argument if too few rows remain.
[[nodiscard]] TrainingSet make_training_set(const FeatureSet&, double barrier_ticks, int horizon_rows);

// Throws std::invalid_argument if the set has fewer than 50 rows or only one class.
[[nodiscard]] std::shared_ptr<const SignalModel> train_signal_model(const TrainingSet&, const SignalConfig&);
// Mean AUC over purged k-fold test sets (folds with a single class are skipped).
[[nodiscard]] double purged_cv_auc(const TrainingSet&, const SignalConfig&, int k, double embargo_frac);

// `trained` must come from train_signal_model (a null pointer throws std::invalid_argument).
std::unique_ptr<backtest::Strategy> make_signal_strategy(const SignalConfig&, SymbolId, std::shared_ptr<const void> trained);

}  // namespace meridian::alpha
