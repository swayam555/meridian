#include "meridian/numerics/eigen.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace meridian::numerics {

SymEig sym_eigen(const Mat& a0, double tol, int max_sweeps) {
    if (a0.rows != a0.cols) throw std::invalid_argument("sym_eigen: matrix must be square");
    const int n = a0.rows;
    Mat a(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            const double v = 0.5 * (a0(i, j) + a0(j, i));
            if (!std::isfinite(v)) throw std::invalid_argument("sym_eigen: non-finite entry");
            a(i, j) = v;
        }
    }
    Mat v = Mat::identity(n);
    double fro2 = 0;
    for (double x : a.a) fro2 += x * x;
    const double fro = std::sqrt(fro2);
    SymEig out;
    for (int sweep = 0; sweep < max_sweeps; ++sweep) {
        double off2 = 0;
        for (int p = 0; p < n; ++p) {
            for (int q = p + 1; q < n; ++q) off2 += 2.0 * a(p, q) * a(p, q);
        }
        if (std::sqrt(off2) <= tol * fro) break;
        ++out.sweeps;
        for (int p = 0; p < n - 1; ++p) {
            for (int q = p + 1; q < n; ++q) {
                const double apq = a(p, q);
                if (apq == 0.0) continue;
                const double theta = (a(q, q) - a(p, p)) / (2.0 * apq);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < n; ++k) {  // A <- J' A J on columns p, q, then rows p, q
                    const double akp = a(k, p), akq = a(k, q);
                    a(k, p) = c * akp - s * akq;
                    a(k, q) = s * akp + c * akq;
                }
                for (int k = 0; k < n; ++k) {
                    const double apk = a(p, k), aqk = a(q, k);
                    a(p, k) = c * apk - s * aqk;
                    a(q, k) = s * apk + c * aqk;
                }
                a(p, q) = a(q, p) = 0.0;
                for (int k = 0; k < n; ++k) {
                    const double vkp = v(k, p), vkq = v(k, q);
                    v(k, p) = c * vkp - s * vkq;
                    v(k, q) = s * vkp + c * vkq;
                }
            }
        }
    }
    std::vector<int> order(static_cast<std::size_t>(n));
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int i, int j) { return a(i, i) < a(j, j); });
    out.values.resize(static_cast<std::size_t>(n));
    out.vectors = Mat(n, n);
    for (int c = 0; c < n; ++c) {
        const int src = order[static_cast<std::size_t>(c)];
        out.values[static_cast<std::size_t>(c)] = a(src, src);
        double sign = 1.0;
        for (int r = 0; r < n; ++r) {
            if (std::fabs(v(r, src)) > 1e-10) {
                sign = v(r, src) > 0 ? 1.0 : -1.0;
                break;
            }
        }
        for (int r = 0; r < n; ++r) out.vectors(r, c) = sign * v(r, src);
    }
    return out;
}

Mat expm_sym(const Mat& a) {
    const SymEig e = sym_eigen(a);
    const int n = a.rows;
    Mat scaled(n, n);
    for (int j = 0; j < n; ++j) {
        const double ev = std::exp(e.values[static_cast<std::size_t>(j)]);
        for (int i = 0; i < n; ++i) scaled(i, j) = e.vectors(i, j) * ev;
    }
    Mat out(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j <= i; ++j) {
            double s = 0;
            for (int k = 0; k < n; ++k) s += scaled(i, k) * e.vectors(j, k);
            out(i, j) = out(j, i) = s;
        }
    }
    return out;
}

}  // namespace meridian::numerics
