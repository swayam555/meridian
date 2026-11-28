// Crank-Nicolson / Rannacher time march for the 1-D Black-Scholes PDE in x = ln(S/K), tau = T - t:
//   u_tau = sigma^2/2 u_xx + (r - q - sigma^2/2) u_x - r u.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

#include "meridian/pricing/pde.hpp"
#include "pde_detail.hpp"

namespace meridian::pricing {
namespace {
// 4-point Lagrange interpolation on a uniform grid; t is the position in node units.
double cubic_at(const std::vector<double>& u, double t) {
    const auto n = static_cast<std::ptrdiff_t>(u.size()) - 1;
    const auto i = std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(std::floor(t)) - 1, 0, n - 3);
    const double s = t - static_cast<double>(i);
    const auto at = [&](std::ptrdiff_t k) { return u[static_cast<std::size_t>(i + k)]; };
    return -at(0) * (s - 1) * (s - 2) * (s - 3) / 6.0 + at(1) * s * (s - 2) * (s - 3) / 2.0 -
           at(2) * s * (s - 1) * (s - 3) / 2.0 + at(3) * s * (s - 1) * (s - 2) / 6.0;
}
}  // namespace

double pde_price_1d(double S, double K, double T, double r, double q, double sigma, bool call, bool american,
                    const PdeConfig& cfg) {
    if (!(S > 0.0) || !(K > 0.0) || !(T > 0.0) || !(sigma > 0.0) || cfg.nS < 8 || cfg.nT < 1 || !(cfg.S_max_mult > 1.0) ||
        cfg.rannacher_steps < 0) {
        throw std::invalid_argument("pde_price_1d: need S, K, T, sigma > 0, nS >= 8, nT >= 1, S_max_mult > 1");
    }
    const double nu = r - q - 0.5 * sigma * sigma;
    const double x0 = std::log(S / K);
    const double half = std::max(std::log(cfg.S_max_mult), 6.0 * sigma * std::sqrt(T)) + std::fabs(nu) * T;
    const double want_lo = std::min(0.0, x0) - half, want_hi = std::max(0.0, x0) + half;
    const double h = (want_hi - want_lo) / cfg.nS;
    const double lo = -std::round(-want_lo / h) * h;  // x = 0 (the payoff kink) is a node
    const auto n = static_cast<std::size_t>(cfg.nS);
    const double sgn = call ? 1.0 : -1.0;

    std::vector<double> spot(n + 1), g(n + 1);
    for (std::size_t i = 0; i <= n; ++i) {
        spot[i] = K * std::exp(lo + static_cast<double>(i) * h);
        g[i] = std::max(sgn * (spot[i] - K), 0.0);
    }
    const double diff = 0.5 * sigma * sigma / (h * h), conv = 0.5 * nu / h;
    const detail::Stencil L{diff - conv, -2.0 * diff - r, diff + conv};
    const auto boundary = [&](std::size_t i, double tau) {
        double v = std::max(sgn * (spot[i] * std::exp(-q * tau) - K * std::exp(-r * tau)), 0.0);
        return american ? std::max(v, g[i]) : v;
    };

    // Initial condition: the payoff averaged over each node's cell [x - h/2, x + h/2] (Pooley-Vetzal-Forsyth
    // smoothing of the kink). The American constraint below keeps the exact payoff g.
    std::vector<double> u(n + 1), rhs(n + 1, 0.0), work;
    for (std::size_t i = 0; i <= n; ++i) {
        const double x = lo + static_cast<double>(i) * h;
        const double a = call ? std::max(x - 0.5 * h, 0.0) : x - 0.5 * h;
        const double b = call ? x + 0.5 * h : std::min(x + 0.5 * h, 0.0);
        u[i] = b > a ? sgn * K * (std::exp(a) * std::expm1(b - a) - (b - a)) / h : 0.0;
    }
    const double dt = T / cfg.nT;
    double tau = 0.0;
    const auto step = [&](double step_dt, double theta) {
        const double ex = (1.0 - theta) * step_dt;
        for (std::size_t i = 1; i < n; ++i) rhs[i] = u[i] + ex * (L.lo * u[i - 1] + L.mid * u[i] + L.up * u[i + 1]);
        tau += step_dt;
        u[0] = boundary(0, tau);
        u[n] = boundary(n, tau);
        detail::implicit_solve(L, theta * step_dt, rhs, american ? &g : nullptr, u, work);
    };
    for (int m = 0; m < cfg.nT; ++m) {
        if (m < cfg.rannacher_steps) {
            step(0.5 * dt, 1.0);
            step(0.5 * dt, 1.0);
        } else {
            step(dt, 0.5);
        }
    }
    return cubic_at(u, (x0 - lo) / h);
}

}  // namespace meridian::pricing
