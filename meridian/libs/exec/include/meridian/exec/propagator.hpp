// Transient-impact (propagator) execution: kernels, cost, optimal schedule and the O(M) impact recursion.
// Model (Gatheral 2010): price impact at t is sum over past trades of f(x_j) G(t - t_j). Linear f is the only case
// the optimiser handles; nonlinear f (the ImpactFn exponent) is supported in cost evaluation only.
#pragma once
#include <memory>
#include <span>
#include <vector>

#include "meridian/numerics/linalg.hpp"
#include "meridian/numerics/qp.hpp"

namespace meridian::exec {

class Kernel {
  public:
    virtual ~Kernel() = default;
    [[nodiscard]] virtual double G(double t) const = 0;  // decay kernel, t >= 0
};

// G(t) = sum_m w_m exp(-r_m t); exp_kernel is the single-term case.
class SumExpKernel final : public Kernel {
  public:
    SumExpKernel(std::vector<double> weights, std::vector<double> rates);  // weights > 0, rates > 0, equal sizes
    [[nodiscard]] double G(double t) const override;
    [[nodiscard]] const std::vector<double>& weights() const noexcept { return w_; }
    [[nodiscard]] const std::vector<double>& rates() const noexcept { return r_; }

  private:
    std::vector<double> w_, r_;
};

[[nodiscard]] std::unique_ptr<Kernel> exp_kernel(double rho, double g0 = 1.0);                 // g0 exp(-rho t)
[[nodiscard]] std::unique_ptr<Kernel> power_kernel(double gamma, double t0);                   // (1 + t/t0)^(-gamma)
[[nodiscard]] std::unique_ptr<Kernel> sum_exp_kernel(std::vector<double> weights, std::vector<double> rates);
// Positive NNLS (Lawson-Hanson) of `target` on M exponentials with log-spaced rates over
// [rate_lo / t_max, rate_hi / t_min], fitted to the relative error on a log grid of t in [t_min, t_max]. Terms whose
// weight is zero are dropped.
struct SumExpFitOptions {
    double rate_lo = 0.3, rate_hi = 1.0;  // slow rates must reach below 1 / t_max (tail), fast ones need not exceed 1 / t_min
};
[[nodiscard]] std::unique_ptr<Kernel> fit_sum_exp(const Kernel& target, double t_min, double t_max, int M,
                                                  const SumExpFitOptions& = {});
// max_t |a(t) - b(t)| / |b(t)| on n log-spaced points of [t_min, t_max].
[[nodiscard]] double kernel_max_rel_error(const Kernel& a, const Kernel& b, double t_min, double t_max, int n = 2000);

struct ImpactFn {
    double delta = 1.0, scale = 1.0;
    [[nodiscard]] double f(double v) const;  // scale * sign(v) * |v|^delta
};

// Toeplitz matrix G(|t_i - t_j|) and its smallest eigenvalue; convex means min_eig >= -1e-12.
[[nodiscard]] numerics::Mat kernel_matrix(const Kernel&, std::span<const double> t);
struct KernelCheck {
    bool convex;
    double min_eig;
};
[[nodiscard]] KernelCheck check_kernel(const Kernel&, std::span<const double> t);

// sum_i sum_{j<i} x_i f(x_j) G(t_i - t_j) + sum_i x_i f(x_i) G(0) / 2. t must be non-decreasing, same size as x.
[[nodiscard]] double propagator_cost(std::span<const double> x, std::span<const double> t, const Kernel&, const ImpactFn&);

struct PropagatorOpt {
    std::vector<double> x;  // trade sizes at t, summing to X (empty if the kernel matrix is not PSD)
    double cost;            // propagator_cost with f(v) = v
    bool convex;
    double min_eig;
    numerics::QpStatus status;
};
// Minimises the cost with linear f subject to sum x = X (and x >= 0 if long_only). The symmetrised kernel matrix
// must be PSD, else convex = false, status NonConvex and x empty. Unconstrained: Cholesky; long-only: active-set QP.
[[nodiscard]] PropagatorOpt propagator_optimal(double X, std::span<const double> t, const Kernel&, bool long_only);

// O(M) recursion for sum-exp kernels. trade(t, v) records a trade with impact v = f(x) at time t >= every earlier
// time; impact(t) is sum_j v_j G(t - t_j) over the trades so far (t >= last trade time). Throws std::invalid_argument
// if the kernel is not a SumExpKernel or times go backwards.
class PropagatorState {
  public:
    explicit PropagatorState(const Kernel& sum_exp_only);
    void trade(double t, double signed_f);
    [[nodiscard]] double impact(double t) const;

  private:
    std::vector<double> w_, r_, s_;
    double t_last_ = 0.0;
    bool any_ = false;
};

}  // namespace meridian::exec
