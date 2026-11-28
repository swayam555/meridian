// Random matrix theory: Marchenko-Pastur edges and eigenvalue clipping of a correlation matrix.
#pragma once
#include "meridian/numerics/linalg.hpp"

namespace meridian::risk {

struct MpBounds {
    double lo, hi;
};
// Support edges sigma2 (1 -+ sqrt q)^2 of the MP law for q = p/T in (0, 1].
[[nodiscard]] MpBounds marchenko_pastur(double q, double sigma2 = 1.0);
// Eigenvalues <= hi = (1 + sqrt q)^2 are replaced by their mean (trace preserved), the matrix is rebuilt and rescaled to
// unit diagonal. Input must be a symmetric correlation matrix.
[[nodiscard]] numerics::Mat clip_eigenvalues(const numerics::Mat& corr, double q);

}  // namespace meridian::risk
