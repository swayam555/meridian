#include "meridian/risk/garch.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

#include <qc/rng.hpp>

#include "meridian/numerics/optim.hpp"

namespace meridian::risk {
namespace {
constexpr std::uint16_t kPurposeMonteCarlo = 5;  // core::RngPurpose::MonteCarlo (risk may not depend on core)
const double kHalfLog2Pi = 0.5 * std::log(2.0 * std::numbers::pi);

double sigmoid(double u) { return 1.0 / (1.0 + std::exp(-u)); }

// Per-observation negative log-likelihood (without the constant), +inf for invalid parameters.
double nll_per_obs(double omega, double alpha, double beta, std::span<const double> r, double h0) {
    if (!(omega > 0.0) || alpha < 0.0 || beta < 0.0 || alpha + beta >= 1.0) return std::numeric_limits<double>::infinity();
    double h = h0, s = 0.0;
    for (std::size_t t = 0; t < r.size(); ++t) {
        s += std::log(h) + r[t] * r[t] / h;
        h = omega + alpha * r[t] * r[t] + beta * h;
    }
    return 0.5 * s / static_cast<double>(r.size());
}
}  // namespace

std::vector<double> garch_filter(const Garch11& p, std::span<const double> r) {
    std::vector<double> h(r.size());
    if (r.empty()) return h;
    double m2 = 0.0;
    for (const double x : r) m2 += x * x;
    h[0] = m2 / static_cast<double>(r.size());
    for (std::size_t t = 1; t < r.size(); ++t) h[t] = p.omega + p.alpha * r[t - 1] * r[t - 1] + p.beta * h[t - 1];
    return h;
}

double garch_loglik(const Garch11& p, std::span<const double> r) {
    const std::vector<double> h = garch_filter(p, r);
    double ll = 0.0;
    for (std::size_t t = 0; t < r.size(); ++t) ll -= kHalfLog2Pi + 0.5 * std::log(h[t]) + 0.5 * r[t] * r[t] / h[t];
    return ll;
}

Garch11 garch_fit(std::span<const double> r) {
    if (r.size() < 20) throw std::invalid_argument("garch_fit: need at least 20 observations");
    double m2 = 0.0;
    for (const double x : r) m2 += x * x;
    m2 /= static_cast<double>(r.size());
    if (!(m2 > 0.0) || !std::isfinite(m2)) throw std::invalid_argument("garch_fit: returns must be finite with positive variance");
    const double s = std::sqrt(m2);
    std::vector<double> z(r.size());
    for (std::size_t i = 0; i < r.size(); ++i) z[i] = r[i] / s;  // unit second moment, so h0 = 1

    const auto decode = [](std::span<const double> u, double& om, double& al, double& be) {
        const double pers = sigmoid(u[1]);
        om = std::exp(u[0]);
        al = pers * sigmoid(u[2]);
        be = pers - al;
    };
    const auto obj = [&](std::span<const double> u) {
        double om, al, be;
        decode(u, om, al, be);
        return nll_per_obs(om, al, be, z, 1.0);
    };
    // Starts: (alpha, beta) pairs; omega from variance targeting (omega = 1 - alpha - beta for unit variance).
    const double starts[][2] = {{0.05, 0.90}, {0.10, 0.80}, {0.20, 0.50}};
    numerics::NmResult best{{}, std::numeric_limits<double>::infinity(), 0, false};
    int iters = 0;
    for (const auto& st : starts) {
        const double pers = st[0] + st[1];
        numerics::Vec u0 = {std::log(1.0 - pers), std::log(pers / (1.0 - pers)), std::log(st[0] / st[1])};
        numerics::NmResult res{u0, obj(u0), 0, false};
        for (int restart = 0; restart < 4; ++restart) {  // restarts re-expand the collapsed simplex
            const numerics::NmResult nr = numerics::nelder_mead(obj, res.x, 0.3 / (1 + restart), 1e-15, 4000);
            iters += nr.iters;
            const bool improved = nr.f < res.f - 1e-14;
            if (nr.f <= res.f) res = nr;
            if (!improved && restart > 0) break;
        }
        if (res.f < best.f) best = res;
    }
    double om, al, be;
    decode(best.x, om, al, be);
    Garch11 out{om * m2, al, be, 0.0, iters, best.converged};
    out.loglik = garch_loglik(out, r);
    return out;
}

std::vector<double> garch_simulate(const Garch11& p, std::int64_t n, std::uint64_t seed) {
    if (n < 0) throw std::invalid_argument("garch_simulate: n must be >= 0");
    if (!(p.omega > 0.0) || p.alpha < 0.0 || p.beta < 0.0 || !(p.alpha + p.beta < 1.0)) {
        throw std::invalid_argument("garch_simulate: need omega > 0, alpha, beta >= 0, alpha + beta < 1");
    }
    qc::RngStream rng(seed, 0, kPurposeMonteCarlo);
    std::vector<double> r(static_cast<std::size_t>(n));
    double h = p.omega / (1.0 - p.alpha - p.beta);
    for (auto& x : r) {
        x = std::sqrt(h) * rng.normal();
        h = p.omega + p.alpha * x * x + p.beta * h;
    }
    return r;
}

}  // namespace meridian::risk
