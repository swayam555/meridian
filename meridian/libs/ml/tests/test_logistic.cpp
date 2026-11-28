// Logistic IRLS against an independently written Newton iteration and the gradient condition.
#include <qc/linalg.hpp>
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>

#include "meridian/ml/logistic.hpp"

using namespace meridian::ml;

namespace {
struct Data { Mat X; Vec y; };
Data make(int n, int p, std::uint64_t seed) {
    qc::RngStream rng(seed, 0, 10);
    Data d{Mat(n, p), Vec(static_cast<std::size_t>(n))};
    for (int i = 0; i < n; ++i) {
        double z = -0.3;
        for (int j = 0; j < p; ++j) {
            d.X(i, j) = rng.normal();
            z += (j % 2 ? -0.8 : 1.1) * d.X(i, j);
        }
        d.y[static_cast<std::size_t>(i)] = rng.uniform() < 1.0 / (1.0 + std::exp(-z)) ? 1.0 : 0.0;
    }
    return d;
}
// Mean negative log-likelihood gradient, infinity norm; theta = (b, w); l2 penalises w only.
double grad_inf(const Data& d, const LinearModel& m, double l2) {
    const int n = d.X.rows, p = d.X.cols;
    Vec g(static_cast<std::size_t>(p + 1), 0.0);
    for (int i = 0; i < n; ++i) {
        double z = m.b;
        for (int j = 0; j < p; ++j) z += d.X(i, j) * m.w[static_cast<std::size_t>(j)];
        const double r = 1.0 / (1.0 + std::exp(-z)) - d.y[static_cast<std::size_t>(i)];
        g[0] += r / n;
        for (int j = 0; j < p; ++j) g[static_cast<std::size_t>(j + 1)] += r * d.X(i, j) / n;
    }
    for (int j = 0; j < p; ++j) g[static_cast<std::size_t>(j + 1)] += l2 * m.w[static_cast<std::size_t>(j)] / n;
    double mx = 0;
    for (double v : g) mx = std::fmax(mx, std::fabs(v));
    return mx;
}
// Plain Newton on the log-likelihood with a dense LU solve (no shared code with logistic_irls).
Vec newton(const Data& d, double l2) {
    const int n = d.X.rows, q = d.X.cols + 1;
    Vec th(static_cast<std::size_t>(q), 0.0);
    for (int it = 0; it < 50; ++it) {
        Vec g(static_cast<std::size_t>(q), 0.0);
        qc::Mat H(q, q);
        for (int i = 0; i < n; ++i) {
            Vec x(static_cast<std::size_t>(q));
            x[0] = 1;
            for (int j = 1; j < q; ++j) x[static_cast<std::size_t>(j)] = d.X(i, j - 1);
            double z = 0;
            for (int j = 0; j < q; ++j) z += th[static_cast<std::size_t>(j)] * x[static_cast<std::size_t>(j)];
            const double p = 1.0 / (1.0 + std::exp(-z));
            for (int a = 0; a < q; ++a) {
                g[static_cast<std::size_t>(a)] += (p - d.y[static_cast<std::size_t>(i)]) * x[static_cast<std::size_t>(a)];
                for (int b = 0; b < q; ++b) H(a, b) += p * (1 - p) * x[static_cast<std::size_t>(a)] * x[static_cast<std::size_t>(b)];
            }
        }
        for (int a = 1; a < q; ++a) {
            g[static_cast<std::size_t>(a)] += l2 * th[static_cast<std::size_t>(a)];
            H(a, a) += l2;
        }
        const Vec s = qc::solve_lu(H, g);
        for (int a = 0; a < q; ++a) th[static_cast<std::size_t>(a)] -= s[static_cast<std::size_t>(a)];
    }
    return th;
}
}  // namespace

TEST_CASE("IRLS converges in < 25 iterations with gradient < 1e-10 and matches independent Newton") {
    for (const double l2 : {0.0, 2.0}) {
        const Data d = make(500, 3, 41);
        const LogitResult r = logistic_irls(d.X, d.y, l2);
        CHECK(r.converged);
        CHECK(r.iters < 25);
        CHECK(grad_inf(d, r.m, l2) < 1e-10);
        const Vec th = newton(d, l2);
        // abs 1e-8: both reach the quadratic-convergence floor; the Hessian has smallest eigenvalue ~ 0.05 * n.
        CHECK(qc::test::close(r.m.b, th[0], 1e-8));
        for (int j = 0; j < 3; ++j) CHECK(qc::test::close(r.m.w[static_cast<std::size_t>(j)], th[static_cast<std::size_t>(j + 1)], 1e-8));
    }
}

TEST_CASE("separable data does not converge without l2, and does with l2") {
    Mat X(20, 1);
    Vec y(20);
    for (int i = 0; i < 20; ++i) {
        X(i, 0) = i < 10 ? -1.0 - 0.1 * i : 1.0 + 0.1 * i;
        y[static_cast<std::size_t>(i)] = i < 10 ? 0.0 : 1.0;
    }
    CHECK_FALSE(logistic_irls(X, y, 0.0, 30).converged);
    CHECK(logistic_irls(X, y, 1.0, 100).converged);
}

TEST_CASE("sigmoid is stable at the extremes and rejects bad labels") {
    CHECK(sigmoid(800.0) == 1.0);
    CHECK(sigmoid(-800.0) == 0.0);
    CHECK(qc::test::close(sigmoid(0.0), 0.5, 0.0));
    CHECK(qc::test::close(sigmoid(2.0) + sigmoid(-2.0), 1.0, 1e-15));
    Mat X(3, 1);
    CHECK_THROWS_AS((void)logistic_irls(X, Vec{0, 1, 2}), std::invalid_argument);
}
