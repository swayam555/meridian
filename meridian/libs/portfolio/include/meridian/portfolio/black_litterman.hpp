// Black-Litterman posterior in the He-Litterman parameterisation.
#pragma once
#include "meridian/numerics/linalg.hpp"

namespace meridian::portfolio {

struct BlResult {
    numerics::Vec mu_post;   // pi + tau S P' (P tau S P' + Omega)^{-1} (Q - P pi)
    numerics::Mat cov_post;  // S + M, M = tau S - tau S P' (P tau S P' + Omega)^{-1} P tau S (predictive covariance)
    numerics::Vec w;         // (delta S)^{-1} mu_post, S the PRIOR covariance, so no views gives w_mkt
    numerics::Vec pi;        // delta S w_mkt
};
// P is k x n, Q has size k, Omega is k x k. k = 0 (default Mat, empty Q) means no views.
// Throws std::invalid_argument on size mismatch, delta <= 0, tau <= 0, cov not SPD or P tau S P' + Omega not SPD.
[[nodiscard]] BlResult black_litterman(const numerics::Mat& cov, const numerics::Vec& w_mkt, double delta, double tau,
                                       const numerics::Mat& P, const numerics::Vec& Q, const numerics::Mat& Omega);

}  // namespace meridian::portfolio
