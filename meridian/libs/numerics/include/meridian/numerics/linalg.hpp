// Dense linear algebra (row-major qc::Mat, int indices). ARCHITECTURE 6.3.
// All routines are O(n^3) dense; there is no blocking. Intended for matrices up to a few hundred rows.
#pragma once
#include <optional>
#include <span>
#include <vector>

#include <qc/linalg.hpp>

namespace meridian::numerics {

using Vec = std::vector<double>;
using Mat = qc::Mat;

[[nodiscard]] Mat matmul(const Mat& a, const Mat& b);                 // throws std::invalid_argument on shape mismatch
[[nodiscard]] Mat transpose(const Mat& a);
[[nodiscard]] Vec matvec(const Mat& a, std::span<const double> x);    // throws std::invalid_argument on shape mismatch
[[nodiscard]] double dot(std::span<const double> a, std::span<const double> b);
[[nodiscard]] double norm2(std::span<const double> a);                // scaled, no overflow
[[nodiscard]] double norm_inf(std::span<const double> a);
[[nodiscard]] double mat_norm_inf(const Mat& a);                      // max absolute row sum

// Lower Cholesky factor L with A = L L'; nullopt if A is not square, not finite or not (numerically) SPD.
// Only the lower triangle of A is read.
[[nodiscard]] std::optional<Mat> cholesky(const Mat& a);
[[nodiscard]] Vec cholesky_solve(const Mat& l, std::span<const double> b);   // solves L L' x = b

// P A P' = L D L' for symmetric A (quasi-definite or SPD) with diagonal pivoting (largest |remaining diagonal|).
// L is unit lower triangular, d the diagonal, perm[k] the original index sitting at position k.
// ok is false when a pivot is below 1e-300 in magnitude (singular).
struct Ldlt {
    Mat L;
    Vec d;
    std::vector<int> perm;
    bool ok = false;
};
[[nodiscard]] Ldlt ldlt(const Mat& a);
[[nodiscard]] Vec ldlt_solve(const Ldlt& f, std::span<const double> b);   // solves A x = b

[[nodiscard]] Mat inverse_spd(const Mat& a);                          // throws std::invalid_argument if not SPD

// Householder QR of an m x n matrix: Q is m x m orthogonal, R is m x n upper trapezoidal, A = Q R.
struct Qr {
    Mat Q, R;
};
[[nodiscard]] Qr qr_householder(const Mat& a);
// Least squares min ||A x - b||_2 by QR; requires m >= n and full column rank (std::invalid_argument otherwise).
[[nodiscard]] Vec lstsq(const Mat& a, std::span<const double> b);

}  // namespace meridian::numerics
