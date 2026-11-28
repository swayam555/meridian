// Kernels: convexity (PSD Toeplitz), the sum-exp NNLS fit, the sum-exp kernel.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exec/propagator.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::exec;
using qc::test::close;

namespace {
struct LinearUp final : Kernel {  // non-decreasing: G(t) = 1 + t
    double G(double t) const override { return 1.0 + t; }
};
std::vector<double> grid(int n, std::uint64_t seed) {  // irregular increasing times in [0, 10]
    qc::RngStream rng = core::make_stream(seed, 0, core::RngPurpose::TestData);
    std::vector<double> t(static_cast<std::size_t>(n));
    double cur = 0.0;
    for (double& v : t) v = cur, cur += 0.05 + 0.3 * rng.uniform();
    return t;
}
}  // namespace

TEST_CASE("kernels [H]: exp and power kernels give PSD Toeplitz matrices (Bochner)") {
    const std::vector<double> t = grid(60, 5);
    for (double rho : {0.05, 1.0, 30.0}) {
        const KernelCheck c = check_kernel(*exp_kernel(rho), t);
        CHECK(c.convex);
        CHECK(c.min_eig >= -1e-12);
    }
    for (double g : {0.2, 0.4, 0.9}) {
        const KernelCheck c = check_kernel(*power_kernel(g, 0.5), t);
        CHECK(c.convex);
        CHECK(c.min_eig >= -1e-12);
    }
    const KernelCheck s = check_kernel(*sum_exp_kernel({1.0, 0.3, 2.0}, {0.1, 1.0, 12.0}), t);
    CHECK(s.convex);
}

TEST_CASE("kernels [H]: a non-decreasing kernel is flagged non-convex") {
    const std::vector<double> t = grid(30, 6);
    const KernelCheck c = check_kernel(LinearUp{}, t);
    CHECK_FALSE(c.convex);
    CHECK(c.min_eig < -1e-3);
    const PropagatorOpt o = propagator_optimal(1.0, t, LinearUp{}, false);
    CHECK_FALSE(o.convex);
    CHECK(o.status == numerics::QpStatus::NonConvex);
    CHECK(o.x.empty());
}

TEST_CASE("kernels: values and argument checks") {
    CHECK(close(exp_kernel(2.0, 3.0)->G(0.5), 3.0 * std::exp(-1.0), 1e-15));
    CHECK(close(power_kernel(0.4, 2.0)->G(6.0), std::pow(4.0, -0.4), 1e-15));
    CHECK(close(sum_exp_kernel({1.0, 2.0}, {1.0, 3.0})->G(0.2), std::exp(-0.2) + 2.0 * std::exp(-0.6), 1e-15));
    CHECK_THROWS_AS((void)sum_exp_kernel({1.0, -2.0}, {1.0, 3.0}), std::invalid_argument);
    CHECK_THROWS_AS((void)sum_exp_kernel({1.0}, {1.0, 3.0}), std::invalid_argument);
    CHECK_THROWS_AS((void)power_kernel(0.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)fit_sum_exp(*power_kernel(0.4, 1.0), 1.0, 0.5, 4), std::invalid_argument);
    ImpactFn f{0.5, 2.0};
    CHECK(close(f.f(9.0), 6.0, 1e-14));
    CHECK(close(f.f(-9.0), -6.0, 1e-14));
    CHECK(f.f(0.0) == 0.0);
}

TEST_CASE("kernels: sum-exp NNLS fit of the power kernel gamma = 0.4 on [1e-3, 1e3] with M = 12") {
    const auto target = power_kernel(0.4, 1.0);
    const auto fit = fit_sum_exp(*target, 1e-3, 1e3, 12);
    const auto* se = dynamic_cast<const SumExpKernel*>(fit.get());
    REQUIRE(se != nullptr);
    CHECK(se->weights().size() <= 12);
    for (double w : se->weights()) CHECK(w > 0.0);
    const double err = kernel_max_rel_error(*fit, *target, 1e-3, 1e3);
    MESSAGE("max relative error of the 12-term fit: " << err);
    CHECK(err < 0.05);  // hard backstop 5% (WORKPLAN: [S -> hard 5%, soft 1%])
    meridian::testing::soft_in("soft_sumexp_fit_rel_err_lt_1pct", err, 0.0, 0.01);
    // more terms fit better
    const double err24 = kernel_max_rel_error(*fit_sum_exp(*target, 1e-3, 1e3, 24), *target, 1e-3, 1e3);
    MESSAGE("24-term fit error: " << err24);
    CHECK(err24 < err);
    // an exponential whose rate is on the candidate grid (0.01, 0.1, 1, 10) is recovered exactly
    const auto e = exp_kernel(1.0);
    const double e1 = kernel_max_rel_error(*fit_sum_exp(*e, 0.1, 10.0, 4, SumExpFitOptions{0.1, 1.0}), *e, 0.1, 10.0);
    CHECK(e1 < 1e-8);
}
