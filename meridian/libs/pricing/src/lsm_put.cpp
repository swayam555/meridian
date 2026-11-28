// Longstaff-Schwartz American put: polynomial basis in S/K.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "lsm_detail.hpp"

namespace meridian::pricing {
namespace {

double put_payoff(const double* s, double K) { return std::max(K - s[0], 0.0); }

void put_basis(const double* s, double K, int p, std::array<double, detail::kLsmMaxBasis>& x) {
    const double m = s[0] / K;
    double v = 1.0;
    for (int i = 0; i < p; ++i, v *= m) x[static_cast<std::size_t>(i)] = v;
}

}  // namespace

McPrice lsm_american_put(double S, double K, double T, double r, double q, double sigma, const LsmConfig& cfg) {
    detail::lsm_check(cfg);
    if (!(S > 0.0) || !(K > 0.0) || !(T > 0.0) || !(sigma > 0.0) || cfg.steps < 1 || cfg.basis_degree < 1 ||
        cfg.basis_degree > 6) {
        throw std::invalid_argument("lsm_american_put: need S, K, T, sigma > 0, steps >= 1, basis_degree in 1..6");
    }
    const double dt = T / cfg.steps;
    detail::LsmProblem pb;
    pb.S0 = {S, 0.0};
    pb.K = K;
    pb.drift = (r - q - 0.5 * sigma * sigma) * dt;
    pb.vol = sigma * std::sqrt(dt);
    pb.disc = std::exp(-r * dt);
    pb.dates = cfg.steps;
    pb.p = cfg.basis_degree + 1;
    pb.payoff = put_payoff;
    pb.basis = put_basis;
    const McPrice cont = detail::lsm_run(pb, cfg);
    // Exercise at t = 0: one yes/no decision against the estimate that would otherwise be reported.
    const double now = std::max(K - S, 0.0);
    return now > cont.price ? McPrice{now, 0.0} : cont;
}

}  // namespace meridian::pricing
