// Propagator cost, kernel checks, the optimal schedule (QP) and the O(M) impact recursion.
#include <cmath>
#include <stdexcept>

#include "meridian/exec/propagator.hpp"
#include "meridian/numerics/eigen.hpp"

namespace meridian::exec {
using numerics::Mat;
using numerics::Vec;

double ImpactFn::f(double v) const {
    if (v == 0.0) return 0.0;
    return scale * (v > 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(v), delta);
}

Mat kernel_matrix(const Kernel& k, std::span<const double> t) {
    const int n = static_cast<int>(t.size());
    Mat G(n, n);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j <= i; ++j) G(i, j) = G(j, i) = k.G(std::fabs(t[static_cast<std::size_t>(i)] - t[static_cast<std::size_t>(j)]));
    return G;
}

KernelCheck check_kernel(const Kernel& k, std::span<const double> t) {
    if (t.empty()) throw std::invalid_argument("check_kernel: empty time grid");
    const numerics::SymEig e = numerics::sym_eigen(kernel_matrix(k, t));
    return {e.values.front() >= -1e-12, e.values.front()};
}

double propagator_cost(std::span<const double> x, std::span<const double> t, const Kernel& k, const ImpactFn& f) {
    if (x.size() != t.size()) throw std::invalid_argument("propagator_cost: x and t must have equal sizes");
    std::vector<double> fx(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) fx[i] = f.f(x[i]);
    const double g0 = k.G(0.0);
    double cost = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (i > 0 && t[i] < t[i - 1]) throw std::invalid_argument("propagator_cost: t must be non-decreasing");
        double conv = 0.0;
        for (std::size_t j = 0; j < i; ++j) conv += fx[j] * k.G(t[i] - t[j]);
        cost += x[i] * conv + 0.5 * x[i] * fx[i] * g0;
    }
    return cost;
}

PropagatorOpt propagator_optimal(double X, std::span<const double> t, const Kernel& k, bool long_only) {
    const int n = static_cast<int>(t.size());
    if (n < 1) throw std::invalid_argument("propagator_optimal: empty time grid");
    PropagatorOpt out{{}, std::nan(""), false, 0.0, numerics::QpStatus::NonConvex};
    const Mat G = kernel_matrix(k, t);
    const numerics::SymEig e = numerics::sym_eigen(G);
    out.min_eig = e.values.front();
    out.convex = out.min_eig >= -1e-12;
    if (!out.convex) return out;
    Mat Gs = G;  // tiny ridge: PSD kernels give singular matrices only for coinciding times
    const double ridge = out.min_eig > 1e-13 ? 0.0 : 1e-12 * G(0, 0);
    for (int i = 0; i < n; ++i) Gs(i, i) += ridge;
    if (!long_only) {
        const auto L = numerics::cholesky(Gs);
        if (!L) return out.status = numerics::QpStatus::NonConvex, out.convex = false, out;
        const Vec ones(static_cast<std::size_t>(n), 1.0);
        Vec z = numerics::cholesky_solve(*L, ones);  // G^{-1} 1
        double s = 0.0;
        for (double v : z) s += v;
        for (double& v : z) v *= X / s;
        out.x = std::move(z);
        out.status = numerics::QpStatus::Solved;
    } else {
        Mat CE(1, n), CI(n, n);
        for (int i = 0; i < n; ++i) CE(0, i) = 1.0, CI(i, i) = 1.0;
        const numerics::QpResult r = numerics::qp_active_set(Gs, Vec(static_cast<std::size_t>(n), 0.0), CE, {X}, CI,
                                                             Vec(static_cast<std::size_t>(n), 0.0));
        out.status = r.status;
        if (r.status != numerics::QpStatus::Solved && r.status != numerics::QpStatus::SolvedInaccurate) return out;
        out.x = r.x;
    }
    out.cost = propagator_cost(out.x, t, k, ImpactFn{});
    return out;
}

PropagatorState::PropagatorState(const Kernel& k) {
    const auto* se = dynamic_cast<const SumExpKernel*>(&k);
    if (!se) throw std::invalid_argument("PropagatorState: kernel must be a SumExpKernel");
    w_ = se->weights(), r_ = se->rates();
    s_.assign(w_.size(), 0.0);
}

void PropagatorState::trade(double t, double signed_f) {
    if (any_ && t < t_last_) throw std::invalid_argument("PropagatorState::trade: time went backwards");
    const double dt = any_ ? t - t_last_ : 0.0;
    for (std::size_t m = 0; m < s_.size(); ++m) s_[m] = s_[m] * std::exp(-r_[m] * dt) + w_[m] * signed_f;
    t_last_ = t, any_ = true;
}

double PropagatorState::impact(double t) const {
    if (!any_) return 0.0;
    if (t < t_last_) throw std::invalid_argument("PropagatorState::impact: time before the last trade");
    double v = 0.0;
    for (std::size_t m = 0; m < s_.size(); ++m) v += s_[m] * std::exp(-r_[m] * (t - t_last_));
    return v;
}

}  // namespace meridian::exec
