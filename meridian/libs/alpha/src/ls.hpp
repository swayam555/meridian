// Internal: thin Householder least squares for tall, narrow designs (the library's regressions have <= ~30 columns
// and up to 1e5 rows; numerics::lstsq forms the full m x m Q, which is far too large here).
#pragma once
#include <span>
#include <vector>

#include "meridian/numerics/linalg.hpp"

namespace meridian::alpha::detail {

struct LsFit {
    numerics::Vec beta;
    double rss = 0.0;
    int dof = 0;                // rows - cols
    numerics::Mat xtx_inv;      // (X'X)^{-1}
    bool ok = false;            // false if X is (numerically) rank deficient or has fewer rows than columns
};

// y = X beta + e. X is rows x cols, row-major.
[[nodiscard]] LsFit ls_fit(const numerics::Mat& X, std::span<const double> y);

// RSS of the nested regressions on the first j columns of X, for j = 0 .. cols, from one QR factorisation.
// Empty if X is rank deficient or has fewer rows than columns.
[[nodiscard]] std::vector<double> ls_nested_rss(const numerics::Mat& X, std::span<const double> y);

// Residuals of every column of Y after projecting on the columns of Z (Z with zero columns returns Y).
// Throws std::invalid_argument if Z is rank deficient or the row counts differ.
[[nodiscard]] numerics::Mat ls_residuals(const numerics::Mat& Z, const numerics::Mat& Y);

}  // namespace meridian::alpha::detail
