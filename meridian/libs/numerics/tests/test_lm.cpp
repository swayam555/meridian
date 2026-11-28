// Levenberg-Marquardt. The first three cases are roughvol/tests/test_lm.cpp unchanged except names; the rest cover the
// finite-difference mode added in numerics. Iteration counts are implementation details [S]: printed, never checked.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <vector>

#include "meridian/numerics/optim.hpp"

using namespace meridian::numerics;

namespace {
void rosenbrock(std::span<const double> x, std::vector<double>& r, Mat* J) {
    r = {10.0 * (x[1] - x[0] * x[0]), 1.0 - x[0]};
    if (J) {
        *J = Mat(2, 2);
        (*J)(0, 0) = -20.0 * x[0];
        (*J)(0, 1) = 10.0;
        (*J)(1, 0) = -1.0;
        (*J)(1, 1) = 0.0;
    }
}
}  // namespace

TEST_CASE("LM: Rosenbrock") {
    ResidualFn f = rosenbrock;
    LmOptions o;
    o.max_iter = 200;
    const auto res = levenberg_marquardt(f, {-1.2, 1.0}, o);
    CHECK(res.converged);
    CHECK(std::fabs(res.x[0] - 1.0) <= 1e-8);
    CHECK(std::fabs(res.x[1] - 1.0) <= 1e-8);
    MESSAGE("Rosenbrock: " << res.iterations << " iterations, " << res.evaluations << " evaluations, reason " << res.reason);
}

TEST_CASE("LM: linear least squares equals the normal equations") {
    qc::RngStream rng(6001, 0, 1);
    const int m = 20, n = 4;
    Mat A(m, n);
    std::vector<double> y(m);
    for (int i = 0; i < m; ++i) {
        for (int j = 0; j < n; ++j) A(i, j) = rng.normal();
        y[static_cast<std::size_t>(i)] = rng.normal();
    }
    ResidualFn f = [&](std::span<const double> x, std::vector<double>& r, Mat* J) {
        r.assign(m, 0.0);
        for (int i = 0; i < m; ++i) {
            double s = -y[static_cast<std::size_t>(i)];
            for (int j = 0; j < n; ++j) s += A(i, j) * x[static_cast<std::size_t>(j)];
            r[static_cast<std::size_t>(i)] = s;
        }
        if (J) *J = A;
    };
    Mat N(n, n);
    std::vector<double> b(n, 0.0);
    for (int a = 0; a < n; ++a) {
        for (int c = 0; c < n; ++c) {
            for (int i = 0; i < m; ++i) N(a, c) += A(i, a) * A(i, c);
        }
        for (int i = 0; i < m; ++i) b[static_cast<std::size_t>(a)] += A(i, a) * y[static_cast<std::size_t>(i)];
    }
    const auto ref = qc::solve_cholesky(N, b);
    LmOptions o;
    o.max_iter = 100;
    const auto res = levenberg_marquardt(f, std::vector<double>(n, 0.0), o);
    for (int j = 0; j < n; ++j) CHECK(std::fabs(res.x[static_cast<std::size_t>(j)] - ref[static_cast<std::size_t>(j)]) <= 1e-10);
}

namespace {
struct ExpFit {
    std::vector<double> t, y;
    ExpFit() {
        for (int i = 0; i < 10; ++i) {
            t.push_back(i);
            y.push_back(3.0 * std::exp(-0.7 * i) + 0.5);
        }
    }
    void operator()(std::span<const double> x, std::vector<double>& r, Mat* J) const {
        r.assign(t.size(), 0.0);
        if (J) *J = Mat(static_cast<int>(t.size()), 3);
        for (std::size_t i = 0; i < t.size(); ++i) {
            const double e = std::exp(x[1] * t[i]);
            r[i] = x[0] * e + x[2] - y[i];
            if (J) {
                (*J)(static_cast<int>(i), 0) = e;
                (*J)(static_cast<int>(i), 1) = x[0] * t[i] * e;
                (*J)(static_cast<int>(i), 2) = 1.0;
            }
        }
    }
};
}  // namespace

TEST_CASE("LM: exponential fit, monotone cost, max_iter reporting") {
    ExpFit fit;
    ResidualFn f = fit;
    LmOptions o;
    o.max_iter = 200;
    const auto res = levenberg_marquardt(f, {1.0, -0.1, 0.0}, o);
    CHECK(res.converged);
    CHECK(std::fabs(res.x[0] - 3.0) <= 1e-8);
    CHECK(std::fabs(res.x[1] + 0.7) <= 1e-8);
    CHECK(std::fabs(res.x[2] - 0.5) <= 1e-8);
    bool monotone = true;
    for (std::size_t i = 1; i < res.trace.size(); ++i) monotone = monotone && res.trace[i].cost <= res.trace[i - 1].cost;
    CHECK(monotone);
    CHECK(res.trace.size() >= 3);
    LmOptions o2;
    o2.max_iter = 2;
    const auto r2 = levenberg_marquardt(f, {1.0, -0.1, 0.0}, o2);
    CHECK_FALSE(r2.converged);
    CHECK(r2.reason == "max_iter");
    CHECK(r2.iterations == 2);
}

TEST_CASE("LM: finite-difference Jacobian (J = nullptr) reaches the same minimum") {
    // Zero-residual problems have their minimum independent of J, so 1e-6 is generous for a 1e-7-step forward difference.
    int jac_calls = 0;
    ResidualFn counting = [&](std::span<const double> x, std::vector<double>& r, Mat* J) {
        if (J) ++jac_calls;
        rosenbrock(x, r, J);
    };
    LmOptions fd;
    fd.max_iter = 300;
    fd.fd_jacobian = true;  // J is never requested
    const auto a = levenberg_marquardt(counting, {-1.2, 1.0}, fd);
    CHECK(jac_calls == 0);
    CHECK(std::fabs(a.x[0] - 1.0) <= 1e-6);
    CHECK(std::fabs(a.x[1] - 1.0) <= 1e-6);
    // a callback that ignores a non-null J also triggers the fallback
    ResidualFn ignores = [](std::span<const double> x, std::vector<double>& r, Mat*) {
        r = {10.0 * (x[1] - x[0] * x[0]), 1.0 - x[0]};
    };
    LmOptions o;
    o.max_iter = 300;
    const auto b = levenberg_marquardt(ignores, {-1.2, 1.0}, o);
    CHECK(std::fabs(b.x[0] - 1.0) <= 1e-6);
    CHECK(std::fabs(b.x[1] - 1.0) <= 1e-6);
    MESSAGE("FD Rosenbrock: " << a.iterations << " iterations, " << a.evaluations << " evaluations");
    ExpFit fit;
    ResidualFn g = [&](std::span<const double> x, std::vector<double>& r, Mat*) { fit(x, r, nullptr); };
    const auto c = levenberg_marquardt(g, {1.0, -0.1, 0.0}, o);
    CHECK(c.converged);
    CHECK(std::fabs(c.x[1] + 0.7) <= 1e-6);
}

TEST_CASE("LM: a wrong Jacobian shape is a programmer error") {
    ResidualFn bad = [](std::span<const double>, std::vector<double>& r, Mat* J) {
        r = {1.0, 2.0};
        if (J) *J = Mat(3, 1);
    };
    CHECK_THROWS_AS((void)levenberg_marquardt(bad, {0.0}, {}), std::invalid_argument);
}
