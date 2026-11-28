#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {
namespace {

// Max KKT violation of  (1/2n)||r||^2 + lam (a|w|_1 + (1-a)/2 |w|^2)  at w, with r = yc - Xc w recomputed here.
double kkt(const Mat& Xc, const Vec& yc, const Vec& w, double lam, double a) {
    const int n = Xc.rows, p = Xc.cols;
    Vec r = yc;
    for (int i = 0; i < n; ++i) {
        double s = 0.0;
        for (int j = 0; j < p; ++j) s += Xc(i, j) * w[static_cast<std::size_t>(j)];
        r[static_cast<std::size_t>(i)] -= s;
    }
    double worst = 0.0;
    for (int j = 0; j < p; ++j) {
        double z = 0.0;
        for (int i = 0; i < n; ++i) z += Xc(i, j) * r[static_cast<std::size_t>(i)];
        const double wj = w[static_cast<std::size_t>(j)];
        const double g = -z / n + lam * (1.0 - a) * wj;  // smooth part of the gradient
        const double v = wj != 0.0 ? std::fabs(g + lam * a * (wj > 0 ? 1.0 : -1.0)) : std::fmax(std::fabs(g) - lam * a, 0.0);
        worst = std::fmax(worst, v);
    }
    return worst;
}

}  // namespace

LassoResult elastic_net(const Mat& X, const Vec& y, double lambda, double l1_ratio, double tol, int max_iter) {
    const int n = X.rows, p = X.cols;
    if (n < 1 || p < 1 || static_cast<int>(y.size()) != n) throw std::invalid_argument("elastic_net: bad shapes");
    if (!(lambda >= 0.0) || !std::isfinite(lambda)) throw std::invalid_argument("elastic_net: lambda must be finite and >= 0");
    if (!(l1_ratio >= 0.0 && l1_ratio <= 1.0)) throw std::invalid_argument("elastic_net: l1_ratio must be in [0, 1]");
    if (!(tol > 0.0) || max_iter < 1) throw std::invalid_argument("elastic_net: bad tol or max_iter");
    const auto up = [](int j) { return static_cast<std::size_t>(j); };
    Vec xm(up(p), 0.0);
    double ym = 0.0;
    for (int i = 0; i < n; ++i) {
        ym += y[up(i)];
        for (int j = 0; j < p; ++j) xm[up(j)] += X(i, j);
    }
    ym /= n;
    for (double& m : xm) m /= n;
    Mat Xc(n, p);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < p; ++j) Xc(i, j) = X(i, j) - xm[up(j)];
    Vec yc(up(n));
    for (int i = 0; i < n; ++i) yc[up(i)] = y[up(i)] - ym;
    Vec c(up(p), 0.0);  // (1/n) sum x_ij^2
    for (int j = 0; j < p; ++j) {
        for (int i = 0; i < n; ++i) c[up(j)] += Xc(i, j) * Xc(i, j);
        c[up(j)] /= n;
    }
    const double a = l1_ratio, l1 = lambda * a, l2 = lambda * (1.0 - a);
    LassoResult res;
    res.m.w.assign(up(p), 0.0);
    Vec r = yc;
    int it = 0;
    for (; it < max_iter;) {
        for (int j = 0; j < p; ++j) {
            const double cj = c[up(j)];
            if (cj == 0.0) continue;  // constant column: stays zero
            double z = 0.0;
            for (int i = 0; i < n; ++i) z += Xc(i, j) * r[up(i)];
            const double wj = res.m.w[up(j)];
            z = z / n + cj * wj;  // (1/n) x_j' r^{(-j)}
            const double s = std::fabs(z) - l1;
            const double nw = s > 0.0 ? (z > 0 ? s : -s) / (cj + l2) : 0.0;
            if (nw != wj) {
                const double d = wj - nw;
                for (int i = 0; i < n; ++i) r[up(i)] += Xc(i, j) * d;
                res.m.w[up(j)] = nw;
            }
        }
        ++it;
        if (it % 20 == 0) {  // refresh the running residual against drift
            r = yc;
            for (int i = 0; i < n; ++i) {
                double s = 0.0;
                for (int j = 0; j < p; ++j) s += Xc(i, j) * res.m.w[up(j)];
                r[up(i)] -= s;
            }
        }
        if (kkt(Xc, yc, res.m.w, lambda, a) <= tol) break;
    }
    res.iters = it;
    res.kkt_violation = kkt(Xc, yc, res.m.w, lambda, a);
    res.m.b = ym;
    for (int j = 0; j < p; ++j) res.m.b -= xm[up(j)] * res.m.w[up(j)];
    return res;
}

}  // namespace meridian::ml
