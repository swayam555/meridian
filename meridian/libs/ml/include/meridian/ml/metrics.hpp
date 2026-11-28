// Classification and regression scores. All throw std::invalid_argument on a size mismatch or an empty input.
#pragma once
#include <span>

namespace meridian::ml {

// Area under the ROC curve = Mann-Whitney U / (n1 n0) with midranks for tied scores. NaN if one class is missing.
[[nodiscard]] double auc(std::span<const double> score, std::span<const double> y01);
// Mean negative log-likelihood; p is clamped to [1e-15, 1 - 1e-15].
[[nodiscard]] double logloss(std::span<const double> p, std::span<const double> y01);
// Fraction with (p >= thr) == (y > 0.5).
[[nodiscard]] double accuracy(std::span<const double> p, std::span<const double> y01, double thr = 0.5);
// 1 - SSE / SST (NaN if y is constant).
[[nodiscard]] double r2(std::span<const double> yhat, std::span<const double> y);

}  // namespace meridian::ml
