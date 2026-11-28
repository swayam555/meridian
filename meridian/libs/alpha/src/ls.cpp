#include "ls.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::alpha::detail {
namespace {
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

// Householder QR of the m x k matrix X, kept column-major. v(:, j) lives in a[j*m + j ..], R_jj in rdiag[j].
struct Qr {
    int m = 0, k = 0;
    std::vector<double> a, rdiag, vnorm2;
    bool ok = false;

    explicit Qr(const numerics::Mat& X) : m(X.rows), k(X.cols), a(ix(m) * ix(k)), rdiag(ix(k)), vnorm2(ix(k)) {
        for (int i = 0; i < m; ++i)
            for (int j = 0; j < k; ++j) a[ix(j) * ix(m) + ix(i)] = X(i, j);
        ok = m >= k;
        double rmax = 0.0;
        for (int j = 0; j < k && ok; ++j) {
            double* c = &a[ix(j) * ix(m)];
            double scale = 0.0;
            for (int i = j; i < m; ++i) scale = std::max(scale, std::fabs(c[i]));
            if (scale == 0.0) { ok = false; break; }
            double s = 0.0;
            for (int i = j; i < m; ++i) s += (c[i] / scale) * (c[i] / scale);
            const double norm = scale * std::sqrt(s);
            const double alpha = c[j] > 0 ? -norm : norm;
            c[j] -= alpha;
            double vv = 0.0;
            for (int i = j; i < m; ++i) vv += c[i] * c[i];
            rdiag[ix(j)] = alpha;
            vnorm2[ix(j)] = vv;
            rmax = std::max(rmax, std::fabs(alpha));
            if (vv == 0.0) continue;
            for (int cidx = j + 1; cidx < k; ++cidx) reflect(j, &a[ix(cidx) * ix(m)]);
        }
        for (int j = 0; j < k && ok; ++j)
            if (!(std::fabs(rdiag[ix(j)]) > 1e-12 * rmax)) ok = false;
    }

    // col <- (I - 2 v v'/vv) col, on rows j..m-1.
    void reflect(int j, double* col) const {
        const double vv = vnorm2[ix(j)];
        if (vv == 0.0) return;
        const double* v = &a[ix(j) * ix(m)];
        double t = 0.0;
        for (int i = j; i < m; ++i) t += v[i] * col[i];
        t = 2.0 * t / vv;
        for (int i = j; i < m; ++i) col[i] -= t * v[i];
    }
    // Overwrites b with Q'b.
    void apply_qt(std::vector<double>& b) const {
        for (int j = 0; j < k; ++j) reflect(j, b.data());
    }
    [[nodiscard]] double r(int i, int j) const { return i == j ? rdiag[ix(i)] : a[ix(j) * ix(m) + ix(i)]; }
    // Solves R x = c[0..k).
    [[nodiscard]] std::vector<double> back_solve(const std::vector<double>& c) const {
        std::vector<double> x(ix(k));
        for (int i = k - 1; i >= 0; --i) {
            double s = c[ix(i)];
            for (int j = i + 1; j < k; ++j) s -= r(i, j) * x[ix(j)];
            x[ix(i)] = s / r(i, i);
        }
        return x;
    }
};
}  // namespace

LsFit ls_fit(const numerics::Mat& X, std::span<const double> y) {
    LsFit out;
    if (static_cast<int>(y.size()) != X.rows) throw std::invalid_argument("ls_fit: size mismatch");
    const Qr qr(X);
    if (!qr.ok) return out;
    std::vector<double> b(y.begin(), y.end());
    qr.apply_qt(b);
    out.beta = qr.back_solve(b);
    double rss = 0.0;
    for (int i = X.cols; i < X.rows; ++i) rss += b[ix(i)] * b[ix(i)];
    out.rss = rss;
    out.dof = X.rows - X.cols;
    // (X'X)^{-1} = R^{-1} R^{-T}: column j of R^{-1} solves R x = e_j.
    const int k = X.cols;
    numerics::Mat rinv(k, k);
    for (int j = 0; j < k; ++j) {
        std::vector<double> e(ix(k), 0.0);
        e[ix(j)] = 1.0;
        const auto x = qr.back_solve(e);
        for (int i = 0; i < k; ++i) rinv(i, j) = x[ix(i)];
    }
    out.xtx_inv = numerics::Mat(k, k);
    for (int i = 0; i < k; ++i)
        for (int j = 0; j < k; ++j) {
            double s = 0.0;
            for (int l = 0; l < k; ++l) s += rinv(i, l) * rinv(j, l);
            out.xtx_inv(i, j) = s;
        }
    out.ok = true;
    return out;
}

std::vector<double> ls_nested_rss(const numerics::Mat& X, std::span<const double> y) {
    if (static_cast<int>(y.size()) != X.rows) throw std::invalid_argument("ls_nested_rss: size mismatch");
    const Qr qr(X);
    if (!qr.ok) return {};
    std::vector<double> b(y.begin(), y.end());
    qr.apply_qt(b);
    double tail = 0.0;
    for (int i = X.rows - 1; i >= X.cols; --i) tail += b[ix(i)] * b[ix(i)];
    std::vector<double> rss(ix(X.cols) + 1);
    rss[ix(X.cols)] = tail;
    for (int j = X.cols - 1; j >= 0; --j) rss[ix(j)] = (tail += b[ix(j)] * b[ix(j)]);
    return rss;
}

numerics::Mat ls_residuals(const numerics::Mat& Z, const numerics::Mat& Y) {
    if (Z.cols == 0) return Y;
    if (Z.rows != Y.rows) throw std::invalid_argument("ls_residuals: row counts differ");
    const Qr qr(Z);
    if (!qr.ok) throw std::invalid_argument("ls_residuals: rank deficient regressors");
    numerics::Mat out = Y;
    std::vector<double> b(ix(Y.rows));
    for (int c = 0; c < Y.cols; ++c) {
        for (int i = 0; i < Y.rows; ++i) b[ix(i)] = Y(i, c);
        qr.apply_qt(b);
        const auto beta = qr.back_solve(b);
        for (int i = 0; i < Y.rows; ++i) {
            double fit = 0.0;
            for (int j = 0; j < Z.cols; ++j) fit += Z(i, j) * beta[ix(j)];
            out(i, c) = Y(i, c) - fit;
        }
    }
    return out;
}

}  // namespace meridian::alpha::detail
