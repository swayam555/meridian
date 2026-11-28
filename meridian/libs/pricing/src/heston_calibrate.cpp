// Heston calibration: LM on COS prices.
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

#include "meridian/numerics/optim.hpp"
#include "meridian/pricing/calibrate.hpp"

namespace meridian::pricing {
namespace {
HestonParams from_u(std::span<const double> u) {
    return {std::exp(u[0]), std::exp(u[1]), std::exp(u[2]), std::tanh(u[3]), std::exp(u[4])};
}
}  // namespace

HestonCalibResult heston_calibrate(double S, double r, double q, std::span<const HestonQuote> quotes,
                                   const HestonParams& x0, const HestonCalibConfig& cfg) {
    if (quotes.size() < 5 || !(S > 0.0)) throw std::invalid_argument("heston_calibrate: need S > 0 and >= 5 quotes");
    if (!(x0.kappa > 0 && x0.theta > 0 && x0.sigma > 0 && x0.v0 > 0 && std::fabs(x0.rho) < 1)) {
        throw std::invalid_argument("heston_calibrate: x0 outside the open domain");
    }
    // group quote indices by (T, call)
    std::map<std::pair<double, bool>, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < quotes.size(); ++i) {
        if (!(quotes[i].T > 0.0) || !(quotes[i].K > 0.0)) throw std::invalid_argument("heston_calibrate: bad quote");
        groups[{quotes[i].T, quotes[i].call}].push_back(i);
    }
    const std::size_t m = quotes.size();
    auto model = [&](const HestonParams& p, numerics::Vec& out) {
        out.assign(m, 0.0);
        for (const auto& [key, idx] : groups) {
            const auto cf = heston_cf(r, q, p, key.first);
            std::vector<double> K(idx.size());
            for (std::size_t j = 0; j < idx.size(); ++j) K[j] = quotes[idx[j]].K;
            const auto pr = cos_strip(*cf, S, K, r, q, key.second, cfg.cos);
            for (std::size_t j = 0; j < idx.size(); ++j) out[idx[j]] = pr[j];
        }
    };
    auto resid = [&](std::span<const double> u, numerics::Vec& res, numerics::Mat*) {
        model(from_u(u), res);
        for (std::size_t i = 0; i < m; ++i) res[i] -= quotes[i].price;
    };
    numerics::LmOptions opt;
    opt.max_iter = cfg.max_iter;
    opt.eps_grad = 1e-18;
    opt.eps_step = 1e-14;
    opt.fd_jacobian = true;
    const auto lm = numerics::levenberg_marquardt(
        resid, {std::log(x0.kappa), std::log(x0.theta), std::log(x0.sigma), std::atanh(x0.rho), std::log(x0.v0)}, opt);
    return {from_u(lm.x), std::sqrt(2.0 * lm.cost / static_cast<double>(m)), lm.iterations, lm.evaluations, lm.converged};
}

}  // namespace meridian::pricing
