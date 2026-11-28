// Obizhaeva-Wang: closed-form blocks and rate, the cost closed form X^2 / (rho T + 2), optimality against random
// feasible schedules (3-part and grid), and the grid schedule cost converging to the continuous cost.
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"
#include "meridian/exec/propagator.hpp"

using namespace meridian;
using namespace meridian::exec;
using qc::test::close;

TEST_CASE("ow [H]: x0 = xT = X/(rho T + 2), rate = rho X/(rho T + 2), total = X") {
    for (double rho : {0.1, 1.0, 7.5})
        for (double T : {0.5, 1.0, 10.0}) {
            const double X = 3.7;
            const OwSolution s = ow_optimal(X, T, rho);
            CHECK(close(s.x0, X / (rho * T + 2.0), 1e-12));
            CHECK(close(s.xT, s.x0, 1e-12));
            CHECK(close(s.rate, rho * X / (rho * T + 2.0), 1e-12));
            CHECK(close(s.x0 + s.rate * T + s.xT, X, 1e-12));
        }
    CHECK_THROWS_AS((void)ow_optimal(1.0, 0.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)ow_optimal(1.0, 1.0, 0.0), std::invalid_argument);
}

TEST_CASE("ow [H]: cost of the optimal schedule is X^2/(rho T + 2); a single block costs X^2/2") {
    for (double rho : {0.3, 2.0})
        for (double T : {1.0, 4.0}) {
            const double X = 5.0;
            const OwSolution s = ow_optimal(X, T, rho);
            CHECK(close(ow_cost(T, rho, s.x0, s.rate, s.xT), ow_optimal_cost(X, T, rho), 0.0, 1e-12));
            CHECK(close(ow_cost(T, rho, X, 0.0, 0.0), 0.5 * X * X, 1e-12));
        }
}

TEST_CASE("ow [H]: the optimum beats 100 random feasible 3-part schedules and 100 random grid schedules") {
    const double X = 2.0, T = 3.0, rho = 0.8;
    const double best = ow_optimal_cost(X, T, rho);
    qc::RngStream rng = core::make_stream(1701, 0, core::RngPurpose::TestData);
    for (int i = 0; i < 100; ++i) {
        const double a = rng.uniform(), b = rng.uniform() * (1.0 - a), c = 1.0 - a - b;  // x0, xT, continuous shares
        CHECK(ow_cost(T, rho, a * X, c * X / T, b * X) >= best - 1e-12);
    }
    const auto kern = exp_kernel(rho);
    const int N = 24;
    std::vector<double> t(N + 1);
    for (int k = 0; k <= N; ++k) t[static_cast<std::size_t>(k)] = T * k / N;
    for (int i = 0; i < 100; ++i) {
        std::vector<double> x(N + 1);
        double s = 0.0;
        for (double& v : x) v = rng.uniform() * rng.uniform(), s += v;
        for (double& v : x) v *= X / s;
        CHECK(propagator_cost(x, t, *kern, ImpactFn{}) >= best - 1e-12);  // grid trades are feasible OW schedules
    }
}

TEST_CASE("ow: ow_cost agrees with a fine grid propagator cost; the trapezoid grid is second order (error / 4 per doubling)") {
    const double X = 2.0, T = 3.0, rho = 0.8;
    const OwSolution s = ow_optimal(X, T, rho);
    const auto kern = exp_kernel(rho);
    double err[2];
    int idx = 0;
    for (int N : {400, 800}) {
        // blocks at both ends, continuous part as N-1 interior trades of rate*T/(N-1)... uses grid spacing h = T/N:
        // interior trade rate * h at each interior grid point.
        std::vector<double> t(N + 1), x(N + 1, s.rate * T / N);
        for (int k = 0; k <= N; ++k) t[static_cast<std::size_t>(k)] = T * k / N;
        x.front() = s.x0 + 0.5 * s.rate * T / N, x.back() = s.xT + 0.5 * s.rate * T / N;  // trapezoid ends
        err[idx++] = std::fabs(propagator_cost(x, t, *kern, ImpactFn{}) - ow_optimal_cost(X, T, rho));
    }
    MESSAGE("grid vs continuous OW cost error N=400, 800: " << err[0] << " " << err[1]);
    CHECK(err[0] / err[1] >= 3.6);  // trapezoid rule on a smooth integrand: O(h^2)
    CHECK(err[0] / err[1] <= 4.4);
    CHECK(err[1] < 1e-5);
}
