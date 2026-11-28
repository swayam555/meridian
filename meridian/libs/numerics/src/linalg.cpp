#include "meridian/numerics/linalg.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace meridian::numerics {

namespace {
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }
}  // namespace

Mat matmul(const Mat& a, const Mat& b) {
    if (a.cols != b.rows) throw std::invalid_argument("matmul: shape mismatch");
    Mat c(a.rows, b.cols);
    for (int i = 0; i < a.rows; ++i) {
        for (int k = 0; k < a.cols; ++k) {
            const double aik = a(i, k);
            if (aik == 0.0) continue;
            for (int j = 0; j < b.cols; ++j) c(i, j) += aik * b(k, j);
        }
    }
    return c;
}

Mat transpose(const Mat& a) {
    Mat t(a.cols, a.rows);
    for (int i = 0; i < a.rows; ++i) {
        for (int j = 0; j < a.cols; ++j) t(j, i) = a(i, j);
    }
    return t;
}

Vec matvec(const Mat& a, std::span<const double> x) {
    if (a.cols != static_cast<int>(x.size())) throw std::invalid_argument("matvec: shape mismatch");
    Vec y(ix(a.rows), 0.0);
    for (int i = 0; i < a.rows; ++i) {
        double s = 0;
        for (int j = 0; j < a.cols; ++j) s += a(i, j) * x[ix(j)];
        y[ix(i)] = s;
    }
    return y;
}

double dot(std::span<const double> a, std::span<const double> b) {
    if (a.size() != b.size()) throw std::invalid_argument("dot: size mismatch");
    double s = 0;
    for (std::size_t i = 0; i < a.size(); ++i) s += a[i] * b[i];
    return s;
}

double norm2(std::span<const double> a) {
    double scale = 0;
    for (double v : a) scale = std::max(scale, std::fabs(v));
    if (scale == 0.0 || !std::isfinite(scale)) return scale;
    double s = 0;
    for (double v : a) {
        const double t = v / scale;
        s += t * t;
    }
    return scale * std::sqrt(s);
}

double norm_inf(std::span<const double> a) {
    double m = 0;
    for (double v : a) m = std::max(m, std::fabs(v));
    return m;
}

double mat_norm_inf(const Mat& a) {
    double m = 0;
    for (int i = 0; i < a.rows; ++i) {
        double s = 0;
        for (int j = 0; j < a.cols; ++j) s += std::fabs(a(i, j));
        m = std::max(m, s);
    }
    return m;
}

std::optional<Mat> cholesky(const Mat& a) {
    if (a.rows != a.cols) return std::nullopt;
    const int n = a.rows;
    Mat l(n, n);
    for (int j = 0; j < n; ++j) {
        double d = a(j, j);
        for (int k = 0; k < j; ++k) d -= l(j, k) * l(j, k);
        if (!(d > 0.0) || !std::isfinite(d)) return std::nullopt;
        const double ljj = std::sqrt(d);
        l(j, j) = ljj;
        for (int i = j + 1; i < n; ++i) {
            double s = a(i, j);
            for (int k = 0; k < j; ++k) s -= l(i, k) * l(j, k);
            l(i, j) = s / ljj;
        }
    }
    return l;
}

Vec cholesky_solve(const Mat& l, std::span<const double> b) {
    const int n = l.rows;
    if (l.cols != n || static_cast<int>(b.size()) != n) throw std::invalid_argument("cholesky_solve: shape mismatch");
    Vec y(b.begin(), b.end());
    for (int i = 0; i < n; ++i) {
        double s = y[ix(i)];
        for (int k = 0; k < i; ++k) s -= l(i, k) * y[ix(k)];
        y[ix(i)] = s / l(i, i);
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = y[ix(i)];
        for (int k = i + 1; k < n; ++k) s -= l(k, i) * y[ix(k)];
        y[ix(i)] = s / l(i, i);
    }
    return y;
}

Ldlt ldlt(const Mat& a) {
    if (a.rows != a.cols) throw std::invalid_argument("ldlt: matrix must be square");
    const int n = a.rows;
    Ldlt f;
    f.L = Mat(n, n);
    f.d.assign(ix(n), 0.0);
    f.perm.resize(ix(n));
    for (int i = 0; i < n; ++i) f.perm[ix(i)] = i;
    Mat w = a;  // working copy; the active block is the trailing (n-k) x (n-k) submatrix, lower triangle kept in sync
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < i; ++j) w(j, i) = w(i, j);  // symmetrise from the lower triangle
    }
    f.ok = true;
    for (int k = 0; k < n; ++k) {
        int p = k;
        double best = std::fabs(w(k, k));
        for (int i = k + 1; i < n; ++i) {
            if (std::fabs(w(i, i)) > best) {
                best = std::fabs(w(i, i));
                p = i;
            }
        }
        if (!(best >= 1e-300) || !std::isfinite(best)) {
            f.ok = false;
            return f;
        }
        if (p != k) {
            for (int j = 0; j < n; ++j) std::swap(w(k, j), w(p, j));
            for (int i = 0; i < n; ++i) std::swap(w(i, k), w(i, p));
            for (int j = 0; j < k; ++j) std::swap(f.L(k, j), f.L(p, j));
            std::swap(f.perm[ix(k)], f.perm[ix(p)]);
        }
        const double dk = w(k, k);
        f.d[ix(k)] = dk;
        f.L(k, k) = 1.0;
        for (int i = k + 1; i < n; ++i) f.L(i, k) = w(i, k) / dk;
        for (int i = k + 1; i < n; ++i) {
            const double lik = f.L(i, k) * dk;
            for (int j = k + 1; j <= i; ++j) {
                w(i, j) -= lik * f.L(j, k);
                w(j, i) = w(i, j);
            }
        }
    }
    return f;
}

Vec ldlt_solve(const Ldlt& f, std::span<const double> b) {
    const int n = f.L.rows;
    if (static_cast<int>(b.size()) != n) throw std::invalid_argument("ldlt_solve: size mismatch");
    Vec y(ix(n));
    for (int i = 0; i < n; ++i) y[ix(i)] = b[ix(f.perm[ix(i)])];
    for (int i = 0; i < n; ++i) {
        double s = y[ix(i)];
        for (int k = 0; k < i; ++k) s -= f.L(i, k) * y[ix(k)];
        y[ix(i)] = s;
    }
    for (int i = 0; i < n; ++i) y[ix(i)] /= f.d[ix(i)];
    for (int i = n - 1; i >= 0; --i) {
        double s = y[ix(i)];
        for (int k = i + 1; k < n; ++k) s -= f.L(k, i) * y[ix(k)];
        y[ix(i)] = s;
    }
    Vec x(ix(n));
    for (int i = 0; i < n; ++i) x[ix(f.perm[ix(i)])] = y[ix(i)];
    return x;
}

Mat inverse_spd(const Mat& a) {
    const auto l = cholesky(a);
    if (!l) throw std::invalid_argument("inverse_spd: matrix is not SPD");
    const int n = a.rows;
    Mat inv(n, n);
    Vec e(ix(n), 0.0);
    for (int j = 0; j < n; ++j) {
        e[ix(j)] = 1.0;
        const Vec col = cholesky_solve(*l, e);
        e[ix(j)] = 0.0;
        for (int i = 0; i < n; ++i) inv(i, j) = col[ix(i)];
    }
    for (int i = 0; i < n; ++i) {  // exact symmetry
        for (int j = 0; j < i; ++j) inv(j, i) = inv(i, j) = 0.5 * (inv(i, j) + inv(j, i));
    }
    return inv;
}

Qr qr_householder(const Mat& a) {
    const int m = a.rows, n = a.cols;
    Qr out{Mat::identity(m), a};
    Mat& R = out.R;
    Mat& Q = out.Q;
    Vec v(ix(m));
    const int steps = std::min(m - 1, n);
    for (int k = 0; k < steps; ++k) {
        double scale = 0;
        for (int i = k; i < m; ++i) scale = std::max(scale, std::fabs(R(i, k)));
        if (scale == 0.0) continue;
        double s = 0;
        for (int i = k; i < m; ++i) {
            v[ix(i)] = R(i, k) / scale;
            s += v[ix(i)] * v[ix(i)];
        }
        const double alpha = (v[ix(k)] > 0 ? -1.0 : 1.0) * std::sqrt(s);
        v[ix(k)] -= alpha;
        double vv = 0;
        for (int i = k; i < m; ++i) vv += v[ix(i)] * v[ix(i)];
        if (vv == 0.0) continue;
        for (int j = k; j < n; ++j) {  // R <- (I - 2 v v'/vv) R
            double t = 0;
            for (int i = k; i < m; ++i) t += v[ix(i)] * R(i, j);
            t = 2.0 * t / vv;
            for (int i = k; i < m; ++i) R(i, j) -= t * v[ix(i)];
        }
        for (int i = 0; i < m; ++i) {  // Q <- Q (I - 2 v v'/vv)
            double t = 0;
            for (int j = k; j < m; ++j) t += Q(i, j) * v[ix(j)];
            t = 2.0 * t / vv;
            for (int j = k; j < m; ++j) Q(i, j) -= t * v[ix(j)];
        }
        for (int i = k + 1; i < m; ++i) R(i, k) = 0.0;
    }
    return out;
}

Vec lstsq(const Mat& a, std::span<const double> b) {
    const int m = a.rows, n = a.cols;
    if (static_cast<int>(b.size()) != m) throw std::invalid_argument("lstsq: size mismatch");
    if (m < n) throw std::invalid_argument("lstsq: needs rows >= cols");
    const Qr f = qr_householder(a);
    Vec c(ix(n), 0.0);  // first n entries of Q'b
    for (int j = 0; j < n; ++j) {
        double s = 0;
        for (int i = 0; i < m; ++i) s += f.Q(i, j) * b[ix(i)];
        c[ix(j)] = s;
    }
    double rmax = 0;
    for (int j = 0; j < n; ++j) rmax = std::max(rmax, std::fabs(f.R(j, j)));
    Vec x(ix(n), 0.0);
    for (int i = n - 1; i >= 0; --i) {
        if (!(std::fabs(f.R(i, i)) > 1e-14 * rmax)) throw std::invalid_argument("lstsq: rank deficient");
        double s = c[ix(i)];
        for (int k = i + 1; k < n; ++k) s -= f.R(i, k) * x[ix(k)];
        x[ix(i)] = s / f.R(i, i);
    }
    return x;
}

}  // namespace meridian::numerics
