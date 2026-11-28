// Propagator: QP vs Obizhaeva-Wang (D-13), O(M) state vs the direct O(n^2) sum (D-12), cost identities.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"
#include "meridian/exec/propagator.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::exec;
using qc::test::close;

TEST_CASE("propagator QP vs OW [H]: exp kernel, N = 400, endpoint blocks and interior rate within 1%") {
    const double X = 1.0, T = 1.0, rho = 2.0;
    const int N = 400;
    std::vector<double> t(N + 1);
    for (int k = 0; k <= N; ++k) t[static_cast<std::size_t>(k)] = T * k / N;
    const PropagatorOpt o = propagator_optimal(X, t, *exp_kernel(rho), false);
    REQUIRE(o.convex);
    REQUIRE(o.x.size() == t.size());
    const OwSolution w = ow_optimal(X, T, rho);
    double sum = 0.0;
    for (double v : o.x) sum += v;
    CHECK(close(sum, X, 1e-12));
    CHECK(close(o.x.front(), w.x0, 0.0, 0.01));
    CHECK(close(o.x.back(), w.xT, 0.0, 0.01));
    const double h = T / N;
    for (int k = 1; k < N; ++k) CHECK(close(o.x[static_cast<std::size_t>(k)] / h, w.rate, 0.0, 0.01));
    // the grid optimum is a feasible OW schedule, so it costs at least the continuous optimum, and nearly that
    const double c_star = ow_optimal_cost(X, T, rho);
    CHECK(o.cost >= c_star - 1e-12);
    CHECK(close(o.cost, c_star, 0.0, 0.01));
    // long-only QP gives the same answer (the unconstrained solution is already non-negative)
    const PropagatorOpt lo = propagator_optimal(X, std::span<const double>(t.data(), 41), *exp_kernel(rho), true);
    const PropagatorOpt un = propagator_optimal(X, std::span<const double>(t.data(), 41), *exp_kernel(rho), false);
    REQUIRE(lo.x.size() == 41);
    for (std::size_t k = 0; k < 41; ++k) CHECK(close(lo.x[k], un.x[k], 1e-6));
}

TEST_CASE("propagator: QP optimum beats random feasible schedules; closed form of the exp-kernel optimum") {
    const double X = 3.0, rho = 1.3;
    std::vector<double> t(21);
    for (int k = 0; k <= 20; ++k) t[static_cast<std::size_t>(k)] = 0.2 * k;
    const auto k = exp_kernel(rho);
    const PropagatorOpt o = propagator_optimal(X, t, *k, false);
    // Kac-Murdock-Szego: G^{-1} 1 is proportional to (1, 1-r, ..., 1-r, 1) with r = exp(-rho h)
    const double r = std::exp(-rho * 0.2);
    const double scale = X / (2.0 + 19.0 * (1.0 - r));
    CHECK(close(o.x.front(), scale, 1e-9));
    CHECK(close(o.x[7], scale * (1.0 - r), 1e-9));
    qc::RngStream rng = core::make_stream(1702, 0, core::RngPurpose::TestData);
    for (int i = 0; i < 100; ++i) {
        std::vector<double> x(21);
        double s = 0.0;
        for (double& v : x) v = rng.uniform(), s += v;
        for (double& v : x) v *= X / s;
        CHECK(propagator_cost(x, t, *k, ImpactFn{}) >= o.cost - 1e-12);
    }
}

TEST_CASE("propagator_cost [H]: linear f equals x'Gx/2; nonlinear f is evaluated, not optimised") {
    qc::RngStream rng = core::make_stream(1703, 0, core::RngPurpose::TestData);
    const auto k = sum_exp_kernel({1.0, 0.5}, {0.7, 3.0});
    std::vector<double> t(15), x(15);
    for (std::size_t i = 0; i < t.size(); ++i) t[i] = 0.3 * static_cast<double>(i), x[i] = rng.uniform() - 0.3;
    const numerics::Mat G = kernel_matrix(*k, t);
    double q = 0.0;
    for (int i = 0; i < 15; ++i)
        for (int j = 0; j < 15; ++j) q += x[static_cast<std::size_t>(i)] * G(i, j) * x[static_cast<std::size_t>(j)];
    CHECK(close(propagator_cost(x, t, *k, ImpactFn{}), 0.5 * q, 0.0, 1e-12));
    CHECK(close(propagator_cost(x, t, *k, ImpactFn{1.0, 2.0}), q, 0.0, 1e-12));
    const double c = propagator_cost(x, t, *k, ImpactFn{0.5, 1.0});
    CHECK(std::isfinite(c));
    CHECK_THROWS_AS((void)propagator_cost(std::span<const double>(x.data(), 3), t, *k, ImpactFn{}), std::invalid_argument);
}

TEST_CASE("PropagatorState [H]: the O(M) recursion equals the direct O(n^2) sum (100 random sum-exp kernels)") {
    qc::RngStream rng = core::make_stream(1704, 0, core::RngPurpose::TestData);
    for (int trial = 0; trial < 100; ++trial) {
        const int M = 1 + static_cast<int>(rng.uniform_int(0, 7));
        std::vector<double> w(static_cast<std::size_t>(M)), r(static_cast<std::size_t>(M));
        for (int m = 0; m < M; ++m) w[static_cast<std::size_t>(m)] = 0.1 + rng.uniform(), r[static_cast<std::size_t>(m)] = std::exp(-3.0 + 6.0 * rng.uniform());
        const auto k = sum_exp_kernel(w, r);
        PropagatorState st(*k);
        std::vector<double> ts, fs;
        double t = 0.0, scale = 0.0;
        for (int i = 0; i < 60; ++i) {
            t += rng.uniform() < 0.1 ? 0.0 : 0.05 + rng.uniform();  // some simultaneous trades
            const double f = rng.uniform() - 0.5;
            st.trade(t, f);
            ts.push_back(t), fs.push_back(f);
            double direct = 0.0;
            scale = 0.0;
            for (std::size_t j = 0; j < ts.size(); ++j) direct += fs[j] * k->G(t - ts[j]), scale += std::fabs(fs[j]) * k->G(t - ts[j]);
            CHECK(std::fabs(st.impact(t) - direct) <= 1e-12 * scale);  // rel 1e-12 of the L1 scale (signed sums cancel)
            const double probe = t + 0.37;
            double d2 = 0.0, s2 = 0.0;
            for (std::size_t j = 0; j < ts.size(); ++j) d2 += fs[j] * k->G(probe - ts[j]), s2 += std::fabs(fs[j]) * k->G(probe - ts[j]);
            CHECK(std::fabs(st.impact(probe) - d2) <= 1e-12 * s2);
        }
    }
    PropagatorState empty(*exp_kernel(1.0));
    CHECK(empty.impact(5.0) == 0.0);
    empty.trade(2.0, 1.0);
    CHECK_THROWS_AS(empty.trade(1.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)empty.impact(1.0), std::invalid_argument);
    CHECK_THROWS_AS(PropagatorState(*power_kernel(0.4, 1.0)), std::invalid_argument);
}
