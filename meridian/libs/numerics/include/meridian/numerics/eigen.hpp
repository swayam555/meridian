// Symmetric eigendecomposition (cyclic Jacobi) and the matrix exponential built on it.
#pragma once
#include "meridian/numerics/linalg.hpp"

namespace meridian::numerics {

// A = V diag(values) V'. Values ascending. Each eigenvector (column of V) has unit norm and its first component with
// magnitude above 1e-10 is positive (sign convention). `sweeps` is the number of full Jacobi sweeps performed.
struct SymEig {
    Vec values;
    Mat vectors;
    int sweeps = 0;
};
// Reads the average (A + A')/2. Stops when the off-diagonal Frobenius norm is <= tol * ||A||_F, or after max_sweeps.
// Throws std::invalid_argument if A is not square or contains a non-finite entry.
[[nodiscard]] SymEig sym_eigen(const Mat& a, double tol = 1e-14, int max_sweeps = 100);

// exp(A) for symmetric A via V exp(Lambda) V'.
[[nodiscard]] Mat expm_sym(const Mat& a);

}  // namespace meridian::numerics
