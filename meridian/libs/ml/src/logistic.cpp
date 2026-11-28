#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/ml/logistic.hpp"

namespace meridian::ml {

double sigmoid(double z) {
    if (z >= 0.0) return 1.0 / (1.0 + std::exp(-z));
    const double e = std::exp(z);
    return e / (1.0 + e);
}

Vec sigmoid(const Vec& z) {
    Vec out(z.size());
    for (std::size_t i = 0; i < z.size(); ++i) out[i] = sigmoid(z[i]);
    return out;
}

namespace {
double softplus(double z) { return z > 0 ? z + std::log1p(std::exp(-z)) : std::log1p(std::exp(z)); }

// Objective, with theta = (b, w): mean softplus(z) - y z + l2/(2n) |w|^2.
double objective(const Mat& X, const Vec& y, const Vec& th, double l2) {
    const int n = X.rows, p = X.cols;
    double s = 0.0;
    for (int i = 0; i < n; ++i) {
        double z = th[0];
        for (int j = 0; j < p; ++j) z += X(i, j) * th[static_cast<std::size_t>(j + 1)];
        s += softplus(z) - y[static_cast<std::size_t>(i)] * z;
    }
    double pen = 0.0;
    for (int j = 1; j <= p; ++j) pen += th[static_cast<std::size_t>(j)] * th[static_cast<std::size_t>(j)];
    return s / n + 0.5 * l2 * pen / n;
}
}  // namespace

LogitResult logistic_irls(const Mat& X, const Vec& y01, double l2, int max_iter, double tol) {
    const int n = X.rows, p = X.cols, q = p + 1;
    if (n < 1 || p < 1 || static_cast<int>(y01.size()) != n) throw std::invalid_argument("logistic_irls: bad shapes");
    if (!(l2 >= 0.0) || max_iter < 1 || !(tol > 0.0)) throw std::invalid_argument("logistic_irls: bad l2/max_iter/tol");
    for (const double v : y01)
        if (v != 0.0 && v != 1.0) throw std::invalid_argument("logistic_irls: labels must be 0 or 1");
    const auto u = [](int i) { return static_cast<std::size_t>(i); };
    Vec th(u(q), 0.0);  // th[0] = intercept
    double ybar = 0.0;
    for (const double v : y01) ybar += v;
    ybar /= n;
    if (ybar > 0.0 && ybar < 1.0) th[0] = std::log(ybar / (1.0 - ybar));
    double f = objective(X, y01, th, l2);
    LogitResult res;
    res.iters = 0;
    res.converged = false;
    Vec grad(u(q)), z(u(n)), pr(u(n));
    Mat H(q, q);
    for (int it = 0; it <= max_iter; ++it) {
        std::fill(grad.begin(), grad.end(), 0.0);
        for (int a = 0; a < q; ++a)
            for (int b = 0; b <= a; ++b) H(a, b) = 0.0;
        for (int i = 0; i < n; ++i) {
            double zi = th[0];
            for (int j = 0; j < p; ++j) zi += X(i, j) * th[u(j + 1)];
            const double pi = sigmoid(zi);
            const double wi = std::fmax(pi * (1.0 - pi), 1e-12);
            const double r = pi - y01[u(i)];
            grad[0] += r;
            for (int j = 0; j < p; ++j) grad[u(j + 1)] += r * X(i, j);
            H(0, 0) += wi;
            for (int a = 0; a < p; ++a) {
                const double xa = X(i, a);
                H(a + 1, 0) += wi * xa;
                for (int b = 0; b <= a; ++b) H(a + 1, b + 1) += wi * xa * X(i, b);
            }
        }
        for (int a = 1; a < q; ++a) grad[u(a)] += l2 * th[u(a)];
        for (int a = 1; a < q; ++a) H(a, a) += l2;
        double gmax = 0.0;
        for (double& g : grad) {
            g /= n;
            gmax = std::fmax(gmax, std::fabs(g));
        }
        res.iters = it;
        if (gmax <= tol) {
            res.converged = true;
            break;
        }
        if (it == max_iter) break;
        for (double& g : grad) g *= n;  // Newton step uses the unscaled gradient and Hessian
        const auto L = numerics::cholesky(H);
        if (!L) break;
        Vec step = numerics::cholesky_solve(*L, grad);
        double t = 1.0;
        Vec cand(u(q));
        for (int k = 0; k < 40; ++k) {
            for (int a = 0; a < q; ++a) cand[u(a)] = th[u(a)] - t * step[u(a)];
            const double fc = objective(X, y01, cand, l2);
            if (fc <= f + 1e-16 * std::fabs(f)) {
                f = fc;
                th = cand;
                break;
            }
            t *= 0.5;
            if (k == 39) {  // no descent: we are at the floating-point floor
                res.converged = gmax <= 1e-8;
                it = max_iter;
            }
        }
        if (it == max_iter) break;
    }
    res.m.b = th[0];
    res.m.w.assign(th.begin() + 1, th.end());
    if (l2 == 0.0 && res.converged) {
        // If the fitted w classifies every row correctly with a strict margin, the data are separable: the MLE does
        // not exist and the vanishing gradient only reflects saturated probabilities.
        bool all_correct = true;
        for (int i = 0; i < n && all_correct; ++i) {
            double zi = th[0];
            for (int j = 0; j < p; ++j) zi += X(i, j) * th[u(j + 1)];
            all_correct = y01[u(i)] > 0.5 ? zi > 0.0 : zi < 0.0;
        }
        if (all_correct) res.converged = false;
    }
    return res;
}

}  // namespace meridian::ml
