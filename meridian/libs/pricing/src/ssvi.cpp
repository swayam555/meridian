// SSVI with power-law phi: slice functions, Gatheral-Jacquier conditions, calibration.
#include "meridian/pricing/ssvi.hpp"

#include <cmath>
#include <set>
#include <stdexcept>

#include "meridian/numerics/optim.hpp"

namespace meridian::pricing {

double ssvi_phi(const SsviParams& p, double theta) {
    return p.eta / (std::pow(theta, p.gamma) * std::pow(1.0 + theta, 1.0 - p.gamma));
}
double ssvi_w(const SsviParams& p, double theta, double k) {
    const double x = ssvi_phi(p, theta) * k + p.rho;
    return 0.5 * theta * (1.0 + p.rho * ssvi_phi(p, theta) * k + std::sqrt(x * x + 1.0 - p.rho * p.rho));
}
double ssvi_dw(const SsviParams& p, double theta, double k) {
    const double ph = ssvi_phi(p, theta), x = ph * k + p.rho;
    return 0.5 * theta * ph * (p.rho + x / std::sqrt(x * x + 1.0 - p.rho * p.rho));
}
double ssvi_d2w(const SsviParams& p, double theta, double k) {
    const double ph = ssvi_phi(p, theta), x = ph * k + p.rho;
    const double r2 = x * x + 1.0 - p.rho * p.rho;
    return 0.5 * theta * ph * ph * (1.0 - p.rho * p.rho) / (r2 * std::sqrt(r2));
}
double ssvi_g(const SsviParams& p, double theta, double k) {
    return durrleman_g(k, ssvi_w(p, theta, k), ssvi_dw(p, theta, k), ssvi_d2w(p, theta, k));
}

SviRaw ssvi_to_raw(const SsviParams& p, double theta) {
    const double ph = ssvi_phi(p, theta);
    return {0.5 * theta * (1.0 - p.rho * p.rho), 0.5 * theta * ph, p.rho, -p.rho / ph, std::sqrt(1.0 - p.rho * p.rho) / ph};
}

bool ssvi_butterfly_condition(double theta, double phi, double rho) {
    const double f = 1.0 + std::fabs(rho);
    return theta * phi * f < 4.0 && theta * phi * phi * f <= 4.0;
}

bool ssvi_calendar_condition(const SsviParams& p, double theta) {
    const double ph = ssvi_phi(p, theta);
    const double d = p.eta * (1.0 - p.gamma) * std::pow(theta, -p.gamma) * std::pow(1.0 + theta, p.gamma - 2.0);
    if (!(d >= 0.0)) return false;
    if (p.rho == 0.0) return true;  // the upper bound is +infinity
    return d < (1.0 + std::sqrt(1.0 - p.rho * p.rho)) * ph / (p.rho * p.rho);
}

bool ssvi_sufficient_no_arb(const SsviParams& p) {
    return p.gamma > 0.0 && p.gamma <= 0.5 && std::fabs(p.rho) < 1.0 && p.eta > 0.0 && p.eta * (1.0 + std::fabs(p.rho)) <= 2.0;
}

SsviFit ssvi_calibrate(std::span<const SsviQuote> q) {
    std::set<double> thetas;
    for (const auto& x : q) {
        if (!(x.theta > 0.0)) throw std::invalid_argument("ssvi_calibrate: theta must be positive");
        thetas.insert(x.theta);
    }
    if (q.size() < 3 || thetas.size() < 2) throw std::invalid_argument("ssvi_calibrate: need >= 3 quotes, >= 2 thetas");
    auto from_u = [](std::span<const double> u) {
        return SsviParams{std::tanh(u[0]), std::exp(u[1]), 1.0 / (1.0 + std::exp(-u[2]))};
    };
    auto resid = [&](std::span<const double> u, numerics::Vec& r, numerics::Mat*) {
        const SsviParams p = from_u(u);
        r.assign(q.size(), 0.0);
        for (std::size_t i = 0; i < q.size(); ++i) r[i] = ssvi_w(p, q[i].theta, q[i].k) - q[i].w;
    };
    numerics::LmOptions opt;
    opt.max_iter = 300;
    opt.eps_grad = 1e-16;
    opt.eps_step = 1e-14;
    opt.fd_jacobian = true;
    numerics::LmResult best;
    best.cost = INFINITY;
    for (double r0 : {-0.6, 0.0, 0.4}) {
        try {
            auto res = numerics::levenberg_marquardt(resid, {std::atanh(r0), std::log(1.0), 0.0}, opt);
            if (res.cost < best.cost) best = std::move(res);
        } catch (const std::exception&) {
        }
    }
    if (!(best.cost < INFINITY)) throw std::runtime_error("ssvi_calibrate: no start produced a finite fit");
    return {from_u(best.x), std::sqrt(2.0 * best.cost / static_cast<double>(q.size())), best.converged};
}

}  // namespace meridian::pricing
