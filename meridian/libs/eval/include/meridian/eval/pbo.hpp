// Probability of backtest overfitting by combinatorially symmetric cross-validation (Bailey, Borwein, Lopez de
// Prado, Zhu). It describes the SELECTION PROCEDURE "pick the in-sample best Sharpe", not any single strategy.
#pragma once
#include <vector>

#include "meridian/numerics/linalg.hpp"

namespace meridian::eval {

inline constexpr int kMaxPboPartitions = 20;  // C(20, 10) = 184756 combinations

struct PboResult {
    double pbo;                    // fraction of combinations with logit <= 0
    std::vector<double> logits;    // one per combination, in lexicographic order of the in-sample block set
    double perf_degradation_slope;  // OLS slope of OOS Sharpe on IS Sharpe of the selected strategy; NaN if undefined
    double prob_loss;              // fraction of combinations where the selected strategy has OOS Sharpe < 0
};

// perf is T x N (rows = periods, columns = strategies). Rows are cut into S contiguous blocks; block b covers rows
// [floor(T b / S), floor(T (b + 1) / S)), so sizes differ by at most 1 when S does not divide T.
// Ties: the in-sample winner is the lowest column index; the out-of-sample rank is the average rank of the tied
// group (rank 1 = worst, N = best), omega = rank / (N + 1). A strategy with zero variance on a subset has Sharpe 0.
// Throws std::invalid_argument unless S is even, 2 <= S <= kMaxPboPartitions, N >= 2, T >= 2 S and all values finite.
[[nodiscard]] PboResult pbo_cscv(const numerics::Mat& perf, int S);

}  // namespace meridian::eval
