// Equal risk contribution (risk parity) weights.
#pragma once
#include "meridian/numerics/linalg.hpp"

namespace meridian::portfolio {

// Cyclic coordinate descent (Griveau-Billion, Richard, Roncalli 2013) on 1/2 x'Sx - (1/n) sum ln x_i, then
// w = x / sum x. Stops when every x_i (Sx)_i is within a relative `tol` of 1/n. Returns an EMPTY vector if that is
// not reached in max_iter sweeps (for example a covariance with a riskless long-only combination).
// Throws std::invalid_argument if cov is not square, not finite or has a non-positive diagonal entry.
[[nodiscard]] numerics::Vec erc(const numerics::Mat& cov, double tol = 1e-12, int max_iter = 10000);

}  // namespace meridian::portfolio
