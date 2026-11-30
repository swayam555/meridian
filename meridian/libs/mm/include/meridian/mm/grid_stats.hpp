// Deflated Sharpe ratio and probability of backtest overfitting for a parameter grid, used by mer_mm.
// meridian::eval implements the same formulas (Bailey and Lopez de Prado; Bailey, Borwein, Lopez de Prado, Zhu), but mm
// may not depend on eval (cmake/allowed_deps.cmake), so this is a compact local copy. It is cross-checked against eval's
// worked-example numbers in test_grid_stats and against `mer_eval` in LIMITS.md. Sharpe ratios are per period; kurtosis
// is non-excess.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace meridian::mm {

struct SharpeStats {
    double sr, skew, kurt;
    std::int64_t n;
};
// sr = mean / sample sd; skew, kurt = 1/n standardised moments. Constant series: sr = 0, skew = 0, kurt = 3.
// Throws std::invalid_argument for fewer than 2 values.
[[nodiscard]] SharpeStats sharpe_stats(std::span<const double> returns);
[[nodiscard]] double psr(double sr, double sr0, std::int64_t n, double skew, double kurt);
// Expected maximum of n_trials Sharpe ratios of variance var_sr under the null of zero skill; 0 for one trial.
[[nodiscard]] double expected_max_sr(std::int64_t n_trials, double var_sr);
[[nodiscard]] double dsr(double sr, std::int64_t n, double skew, double kurt, std::int64_t n_trials, double var_sr);

struct PboOut {
    double pbo;        // fraction of in/out-of-sample splits where the in-sample winner ranks at or below the OOS median
    double prob_loss;  // fraction where the winner has a negative OOS Sharpe
    int splits;
};
// columns[j] is strategy j's return series; all the same length T >= 2 S. S even, 2 <= S <= 16, N >= 2 columns. The
// rows are cut into S contiguous blocks, every choice of S/2 blocks is "in-sample" once. Ties: the lowest column wins
// in-sample and OOS ranks are averaged (rank 1 = worst).
[[nodiscard]] PboOut pbo_cscv(const std::vector<std::vector<double>>& columns, int S);

}  // namespace meridian::mm
