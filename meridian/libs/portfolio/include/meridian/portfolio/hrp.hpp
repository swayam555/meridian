// Hierarchical Risk Parity (Lopez de Prado 2016).
#pragma once
#include <vector>

#include "meridian/numerics/linalg.hpp"

namespace meridian::portfolio {

// Quasi-diagonal leaf order of the single-linkage tree on d_ij = sqrt((1 - rho_ij) / 2). At every merge the child
// that holds the asset with the smallest (variance, row sum of cov, index) goes first, so the order does not depend
// on how the assets are labelled (as long as there are no ties).
// Throws std::invalid_argument if cov is not square, not finite or has a non-positive diagonal entry.
[[nodiscard]] std::vector<int> hrp_order(const numerics::Mat& cov);
// Single linkage, quasi-diagonalisation, recursive bisection at the index midpoint with inverse-variance cluster
// variances. Weights are positive and sum to 1. cov may be singular.
[[nodiscard]] numerics::Vec hrp(const numerics::Mat& cov);

}  // namespace meridian::portfolio
