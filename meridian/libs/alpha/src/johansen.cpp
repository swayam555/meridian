// Johansen (1988, 1991) trace and maximum-eigenvalue tests, following statsmodels coint_johansen step by step so the
// two agree to rounding: detrend levels, regress dY and Y_{-1} on the lagged differences, solve the reduced-rank problem.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "ls.hpp"
#include "meridian/alpha/cointegration.hpp"
#include "meridian/numerics/eigen.hpp"
#include "tables.hpp"

namespace meridian::alpha {
namespace {
using numerics::Mat;
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

// Residuals of every column after a polynomial trend of the given order (0 = demean) over all rows.
Mat detrend(const Mat& A, int order) {
    if (order == 0) {
        Mat out = A;
        for (int j = 0; j < A.cols; ++j) {
            double m = 0.0;
            for (int i = 0; i < A.rows; ++i) m += A(i, j);
            m /= A.rows;
            for (int i = 0; i < A.rows; ++i) out(i, j) -= m;
        }
        return out;
    }
    Mat Z(A.rows, order + 1);
    for (int i = 0; i < A.rows; ++i) {
        double p = 1.0;
        for (int c = order; c >= 0; --c, p *= static_cast<double>(i)) Z(i, c) = p;
    }
    return detail::ls_residuals(Z, A);
}

int case_index(Trend t) { return t == Trend::None ? 0 : t == Trend::Const ? 1 : 2; }

// A' B / rows.
Mat crossprod(const Mat& A, const Mat& B) {
    Mat out(A.cols, B.cols);
    for (int i = 0; i < A.cols; ++i)
        for (int j = 0; j < B.cols; ++j) {
            double s = 0.0;
            for (int r = 0; r < A.rows; ++r) s += A(r, i) * B(r, j);
            out(i, j) = s / A.rows;
        }
    return out;
}
}  // namespace

double johansen_critical(bool trace, Trend trend, int n_minus_r, int level_index) {
    if (n_minus_r < 1 || n_minus_r > detail::kJohRows || level_index < 0 || level_index > 2)
        throw std::invalid_argument("johansen_critical: n - r must be in 1..12 and level_index in 0..2");
    const int c = case_index(trend);
    return trace ? detail::kJohTrace[c][n_minus_r - 1][level_index] : detail::kJohMaxEig[c][n_minus_r - 1][level_index];
}

JohansenResult johansen(const Mat& Y, int lags, Trend trend) {
    const int T = Y.rows, k = Y.cols;
    if (k < 1 || k > detail::kJohRows) throw std::invalid_argument("johansen: 1..12 variables supported");
    if (lags < 0) throw std::invalid_argument("johansen: lags must be >= 0");
    if (T < 4 * k + 2 * lags * k + 10) throw std::invalid_argument("johansen: sample too short");
    const int order = trend == Trend::None ? -1 : trend == Trend::Const ? 0 : 1;

    Mat lev = order < 0 ? Y : detrend(Y, order);
    Mat dx(T - 1, k);
    for (int i = 0; i + 1 < T; ++i)
        for (int j = 0; j < k; ++j) dx(i, j) = lev(i + 1, j) - lev(i, j);
    const int rows = T - 1 - lags;
    Mat z(rows, lags * k), dxt(rows, k), lx(rows, k);
    for (int i = 0; i < rows; ++i) {
        for (int l = 1; l <= lags; ++l)
            for (int j = 0; j < k; ++j) z(i, (l - 1) * k + j) = dx(i + lags - l, j);
        for (int j = 0; j < k; ++j) {
            dxt(i, j) = dx(i + lags, j);
            lx(i, j) = lev(i + 1, j);  // levels lagged one period against dx(i + lags): rows 1 .. T - lags - 1
        }
    }
    if (order > -1) {  // statsmodels demeans the regressors and both sides again on the trimmed sample
        if (lags > 0) z = detrend(z, 0);
        dxt = detrend(dxt, 0);
        lx = detrend(lx, 0);
    }
    const Mat r0 = detail::ls_residuals(z, dxt);
    const Mat rk = detail::ls_residuals(z, lx);

    const Mat skk = crossprod(rk, rk), sk0 = crossprod(rk, r0), s00 = crossprod(r0, r0);
    const Mat s00inv = numerics::inverse_spd(s00);
    const Mat sig = numerics::matmul(numerics::matmul(sk0, s00inv), numerics::transpose(sk0));
    const auto L = numerics::cholesky(skk);
    if (!L) throw std::invalid_argument("johansen: S_kk is not positive definite");

    // M = L^{-1} sig L^{-T} (symmetric); beta = L^{-T} v for the eigenpairs of M.
    Mat linv(k, k);
    for (int c = 0; c < k; ++c)  // solve L x = e_c by forward substitution
        for (int i = 0; i < k; ++i) {
            double s = i == c ? 1.0 : 0.0;
            for (int j = 0; j < i; ++j) s -= (*L)(i, j) * linv(j, c);
            linv(i, c) = s / (*L)(i, i);
        }
    const Mat M = numerics::matmul(numerics::matmul(linv, sig), numerics::transpose(linv));
    const numerics::SymEig es = numerics::sym_eigen(M);  // ascending
    JohansenResult out;
    out.vectors = Mat(k, k);
    for (int j = 0; j < k; ++j) {
        const int src = k - 1 - j;
        out.eig.push_back(std::clamp(es.values[ix(src)], 0.0, 1.0 - 1e-15));
        for (int i = 0; i < k; ++i) {  // beta = L^{-T} v: sum_l linv(l, i) v(l)
            double s = 0.0;
            for (int l = 0; l < k; ++l) s += linv(l, i) * es.vectors(l, src);
            out.vectors(i, j) = s;
        }
    }
    if (out.vectors(0, 0) < 0.0)  // statsmodels: one global sign, positive first element
        for (double& v : out.vectors.a) v = -v;

    const double t = static_cast<double>(rows);
    out.trace.assign(ix(k), 0.0);
    out.max_eig.assign(ix(k), 0.0);
    for (int r = 0; r < k; ++r) {
        double s = 0.0;
        for (int j = r; j < k; ++j) s -= std::log1p(-out.eig[ix(j)]);
        out.trace[ix(r)] = t * s;
        out.max_eig[ix(r)] = -t * std::log1p(-out.eig[ix(r)]);
        out.trace_cv95.push_back(johansen_critical(true, trend, k - r, 1));
        out.max_cv95.push_back(johansen_critical(false, trend, k - r, 1));
    }
    out.rank5 = k;
    for (int r = 0; r < k; ++r)
        if (!(out.trace[ix(r)] > out.trace_cv95[ix(r)])) {
            out.rank5 = r;
            break;
        }
    return out;
}

}  // namespace meridian::alpha
