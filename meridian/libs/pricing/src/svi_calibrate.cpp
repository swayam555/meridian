// Zeliade quasi-explicit SVI slice calibration + Nelder-Mead outer search + LM polish.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/optim.hpp"
#include "meridian/numerics/qp.hpp"
#include "meridian/pricing/svi.hpp"

namespace meridian::pricing {
namespace {
constexpr std::uint16_t kPurposeSvi = 15;
using numerics::Mat;
using numerics::Vec;

struct Inner {
    double sse;
    double a, d, c;
};

// min sum (w_i - a - d y_i - c z_i)^2 over the Zeliade polytope, y = (k - m)/sigma, z = sqrt(y^2 + 1).
Inner solve_inner(std::span<const double> k, std::span<const double> w, double amax, double m, double sigma) {
    const std::size_t n = k.size();
    double s11 = 0, s12 = 0, s13 = 0, s22 = 0, s23 = 0, s33 = 0, t1 = 0, t2 = 0, t3 = 0, ww = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double y = (k[i] - m) / sigma, z = std::sqrt(y * y + 1.0);
        s11 += 1;
        s12 += y;
        s13 += z;
        s22 += y * y;
        s23 += y * z;
        s33 += z * z;
        t1 += w[i];
        t2 += w[i] * y;
        t3 += w[i] * z;
        ww += w[i] * w[i];
    }
    Mat G(3, 3);  // (a, d, c) order; objective = theta' A theta - 2 t' theta + ww, QP form 1/2 x'Gx + g'x with G = 2A
    const double A[3][3] = {{s11, s12, s13}, {s12, s22, s23}, {s13, s23, s33}};
    const double tr = s11 + s22 + s33;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) G(i, j) = 2.0 * A[i][j] + (i == j ? 1e-13 * tr : 0.0);
    }
    const Vec g = {-2.0 * t1, -2.0 * t2, -2.0 * t3};
    Mat CI(6, 3);
    const double rows[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, -1, 1}, {0, 1, 1}, {0, -1, -1}, {0, 1, -1}};
    for (int i = 0; i < 6; ++i) {
        for (int j = 0; j < 3; ++j) CI(i, j) = rows[i][j];
    }
    const Vec ci = {0.0, -amax, 0.0, 0.0, -4.0 * sigma, -4.0 * sigma};
    const auto r = numerics::qp_active_set(G, g, Mat(), Vec(), CI, ci);
    if (r.status != numerics::QpStatus::Solved || r.x.size() != 3) return {INFINITY, 0, 0, 0};
    const double th[3] = {r.x[0], r.x[1], r.x[2]};
    double sse = ww;
    for (int i = 0; i < 3; ++i) {
        sse -= 2.0 * th[i] * (i == 0 ? t1 : i == 1 ? t2 : t3);
        for (int j = 0; j < 3; ++j) sse += th[i] * A[i][j] * th[j];
    }
    return {std::max(sse, 0.0), th[0], th[1], th[2]};
}

SviRaw to_raw(const Inner& in, double m, double sigma) {
    const double b = in.c / sigma;
    const double rho = in.c > 0.0 ? std::clamp(in.d / in.c, -0.999999, 0.999999) : 0.0;
    return {in.a, b, rho, m, sigma};
}

double rmse_of(const SviRaw& p, std::span<const double> k, std::span<const double> w) {
    double s = 0;
    for (std::size_t i = 0; i < k.size(); ++i) {
        const double e = svi_w(p, k[i]) - w[i];
        s += e * e;
    }
    return std::sqrt(s / static_cast<double>(k.size()));
}
}  // namespace

SviFit svi_fit(std::span<const double> k, std::span<const double> w, std::uint64_t seed) {
    const std::size_t n = k.size();
    if (n < 5 || w.size() != n) throw std::invalid_argument("svi_fit: need >= 5 points and one w per k");
    double kmin = k[0], kmax = k[0], amax = w[0];
    std::size_t imin = 0;
    for (std::size_t i = 0; i < n; ++i) {
        kmin = std::min(kmin, k[i]);
        kmax = std::max(kmax, k[i]);
        amax = std::max(amax, w[i]);
        if (w[i] < w[imin]) imin = i;
        if (!(w[i] > 0.0) || !std::isfinite(k[i])) throw std::invalid_argument("svi_fit: need finite k and w > 0");
    }
    const double R = std::max(kmax - kmin, 1e-6);
    double kmean = 0;
    for (double x : k) kmean += x / static_cast<double>(n);

    auto outer = [&](std::span<const double> x) {  // x = (m / R, ln sigma)
        return solve_inner(k, w, amax, x[0] * R, std::exp(x[1])).sse;
    };
    std::vector<std::pair<double, double>> starts;
    for (double m0 : {k[imin], kmean, 0.5 * (kmin + kmax)}) {
        for (double f : {0.05, 0.2, 0.5}) starts.emplace_back(m0, std::log(f * R));
    }
    qc::RngStream rng(seed, 0, kPurposeSvi);
    for (int i = 0; i < 3; ++i) {
        starts.emplace_back(kmin + R * rng.uniform(), std::log(R * (0.02 + 0.6 * rng.uniform())));
    }
    double best_sse = INFINITY, bm = 0, bs = 0;
    for (const auto& [m0, ls0] : starts) {
        const auto nm = numerics::nelder_mead(outer, {m0 / R, ls0}, 0.3, 1e-22, 1500);
        if (nm.f < best_sse) {
            best_sse = nm.f;
            bm = nm.x[0] * R;
            bs = std::exp(nm.x[1]);
        }
    }
    if (!(best_sse < INFINITY)) throw std::runtime_error("svi_fit: the inner QP never solved");
    SviRaw best = to_raw(solve_inner(k, w, amax, bm, bs), bm, bs);

    // LM polish on (a, ln b, atanh rho, m, ln sigma); kept only if it lowers the error and stays in the domain.
    if (best.b > 0.0 && std::fabs(best.rho) < 1.0) {
        auto resid = [&](std::span<const double> u, Vec& r, Mat*) {
            const SviRaw p{u[0], std::exp(u[1]), std::tanh(u[2]), u[3], std::exp(u[4])};
            r.assign(n, 0.0);
            for (std::size_t i = 0; i < n; ++i) r[i] = svi_w(p, k[i]) - w[i];
        };
        numerics::LmOptions opt;
        opt.max_iter = 100;
        opt.eps_grad = 1e-18;
        opt.eps_step = 1e-15;
        opt.fd_jacobian = true;
        try {
            const auto lm = numerics::levenberg_marquardt(
                resid, {best.a, std::log(best.b), std::atanh(best.rho), best.m, std::log(best.sigma)}, opt);
            const SviRaw p{lm.x[0], std::exp(lm.x[1]), std::tanh(lm.x[2]), lm.x[3], std::exp(lm.x[4])};
            if (svi_valid(p) && rmse_of(p, k, w) < rmse_of(best, k, w)) best = p;
        } catch (const std::exception&) {
        }
    }
    return {best, rmse_of(best, k, w)};
}

}  // namespace meridian::pricing
