// SABR: Hagan 2002 and Obloj 2008 implied vols, and the (alpha, rho, nu) calibration.
#include "meridian/pricing/sabr.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/numerics/optim.hpp"

namespace meridian::pricing {
namespace {
void check(double F, double K, double T, double alpha, double beta, double rho, double nu) {
    if (!(F > 0.0) || !(K > 0.0) || !(T > 0.0) || !(alpha > 0.0) || !(beta >= 0.0 && beta <= 1.0) ||
        !(std::fabs(rho) < 1.0) || !(nu >= 0.0)) {
        throw std::invalid_argument("sabr_iv: need F, K, T, alpha > 0, beta in [0,1], |rho| < 1, nu >= 0");
    }
}

// z / x(z) with x(z) = ln((sqrt(1 - 2 rho z + z^2) + z - rho) / (1 - rho)); series 1 - rho z/2 + (2 - 3 rho^2) z^2/12.
double z_over_x(double z, double rho) {
    if (std::fabs(z) < 1e-5) return 1.0 - 0.5 * rho * z + (2.0 - 3.0 * rho * rho) * z * z / 12.0;
    const double x = std::log((std::sqrt(1.0 - 2.0 * rho * z + z * z) + z - rho) / (1.0 - rho));
    return z / x;
}

// 1 + [ (1-b)^2 alpha^2 / (24 (FK)^{1-b}) + rho b nu alpha / (4 (FK)^{(1-b)/2}) + (2 - 3 rho^2) nu^2 / 24 ] T
double time_bracket(double F, double K, double T, double alpha, double beta, double rho, double nu) {
    const double omb = 1.0 - beta;
    const double fk = std::pow(F * K, 0.5 * omb);  // (FK)^{(1-b)/2}
    return 1.0 + (omb * omb * alpha * alpha / (24.0 * fk * fk) + rho * beta * nu * alpha / (4.0 * fk) +
                  (2.0 - 3.0 * rho * rho) * nu * nu / 24.0) *
                     T;
}
}  // namespace

double sabr_iv_hagan(double F, double K, double T, double alpha, double beta, double rho, double nu) {
    check(F, K, T, alpha, beta, rho, nu);
    const double omb = 1.0 - beta;
    const double l = std::log(F / K);
    const double fk = std::pow(F * K, 0.5 * omb);
    const double br = time_bracket(F, K, T, alpha, beta, rho, nu);
    if (l == 0.0) return alpha / std::pow(F, omb) * br;  // eq. (2.18)
    const double z = nu / alpha * fk * l;
    const double l2 = l * l;
    const double den = fk * (1.0 + omb * omb / 24.0 * l2 + omb * omb * omb * omb / 1920.0 * l2 * l2);
    return alpha / den * z_over_x(z, rho) * br;
}

double sabr_iv_obloj(double F, double K, double T, double alpha, double beta, double rho, double nu) {
    check(F, K, T, alpha, beta, rho, nu);
    const double omb = 1.0 - beta;
    const double l = std::log(F / K);
    const double br = time_bracket(F, K, T, alpha, beta, rho, nu);
    if (l == 0.0) return alpha / std::pow(F, omb) * br;
    // D = (F^{1-b} - K^{1-b}) / (1-b), via expm1 so that beta -> 1 and K -> F stay accurate (D -> ln(F/K)).
    const double bl = omb * l;
    const double D = std::pow(K, omb) * (omb == 0.0 ? l : std::expm1(bl) / omb);
    const double z = nu * D / alpha;
    // iv = nu l / x(z) * br = (alpha l / D) * (z / x(z)) * br
    return alpha * (l / D) * z_over_x(z, rho) * br;
}

double sabr_iv(SabrFormula f, double F, double K, double T, double alpha, double beta, double rho, double nu) {
    return f == SabrFormula::Hagan ? sabr_iv_hagan(F, K, T, alpha, beta, rho, nu)
                                   : sabr_iv_obloj(F, K, T, alpha, beta, rho, nu);
}

SabrFit sabr_calibrate(double F, double T, double beta, std::span<const double> K, std::span<const double> iv,
                       SabrFormula f) {
    if (K.size() != iv.size() || K.size() < 3) {
        throw std::invalid_argument("sabr_calibrate: need >= 3 strikes and one vol per strike");
    }
    const std::size_t m = K.size();
    // ATM-ish vol: the quote closest to F, to scale alpha (iv ~ alpha / F^{1-beta}).
    std::size_t atm = 0;
    for (std::size_t i = 1; i < m; ++i) {
        if (std::fabs(std::log(K[i] / F)) < std::fabs(std::log(K[atm] / F))) atm = i;
    }
    const double alpha0 = iv[atm] * std::pow(F, 1.0 - beta);
    auto resid = [&](std::span<const double> u, numerics::Vec& r, numerics::Mat*) {
        const double a = std::exp(u[0]), rho = std::tanh(u[1]), nu = std::exp(u[2]);
        r.assign(m, 0.0);
        for (std::size_t i = 0; i < m; ++i) r[i] = sabr_iv(f, F, K[i], T, a, beta, rho, nu) - iv[i];
    };
    numerics::LmOptions opt;
    opt.max_iter = 200;
    opt.eps_grad = 1e-14;
    opt.eps_step = 1e-14;
    opt.fd_jacobian = true;
    numerics::LmResult best;
    best.cost = INFINITY;
    for (double nu0 : {0.2, 0.6, 1.5}) {
        numerics::LmResult res;
        try {
            res = numerics::levenberg_marquardt(resid, {std::log(alpha0), 0.0, std::log(nu0)}, opt);
        } catch (const std::exception&) {
            continue;
        }
        if (res.cost < best.cost) best = std::move(res);
        if (best.cost < 1e-26) break;
    }
    if (!(best.cost < INFINITY)) throw std::runtime_error("sabr_calibrate: no start produced a finite fit");
    return {std::exp(best.x[0]), std::tanh(best.x[1]), std::exp(best.x[2]), std::sqrt(2.0 * best.cost / m),
            best.converged};
}

}  // namespace meridian::pricing
