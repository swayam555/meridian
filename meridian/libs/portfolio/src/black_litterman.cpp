#include "meridian/portfolio/black_litterman.hpp"

#include <stdexcept>

#include "meridian/portfolio/constraints.hpp"

namespace meridian::portfolio {

using numerics::Mat;
using numerics::Vec;

BlResult black_litterman(const Mat& cov, const Vec& w_mkt, double delta, double tau, const Mat& P, const Vec& Q,
                         const Mat& Omega) {
    detail::check_cov(cov, "black_litterman");
    const int n = cov.rows, k = static_cast<int>(Q.size());
    const auto need = [](bool ok, const char* what) {
        if (!ok) throw std::invalid_argument(what);
    };
    need(static_cast<int>(w_mkt.size()) == n, "black_litterman: w_mkt has the wrong size");
    need(delta > 0 && tau > 0, "black_litterman: delta and tau must be positive");
    need(P.rows == k && (k == 0 || (P.cols == n && Omega.rows == k && Omega.cols == k)),
         "black_litterman: P, Q and Omega sizes disagree");
    const auto ls = numerics::cholesky(cov);
    need(ls.has_value(), "black_litterman: covariance is not SPD");

    BlResult out;
    out.pi = numerics::matvec(cov, w_mkt);
    for (double& v : out.pi) v *= delta;
    out.mu_post = out.pi;
    Mat M = cov;  // posterior covariance of the mean
    for (double& v : M.a) v *= tau;

    if (k > 0) {
        const Mat PtS = numerics::matmul(P, M);  // P (tau S), k x n
        Mat A = numerics::matmul(PtS, numerics::transpose(P));
        for (int i = 0; i < k; ++i) {
            for (int j = 0; j < k; ++j) A(i, j) += Omega(i, j);
        }
        const auto la = numerics::cholesky(A);
        need(la.has_value(), "black_litterman: P tau S P' + Omega is not SPD");
        Vec gap = numerics::matvec(P, out.pi);
        for (int i = 0; i < k; ++i) gap[static_cast<std::size_t>(i)] = Q[static_cast<std::size_t>(i)] - gap[static_cast<std::size_t>(i)];
        const Vec z = numerics::cholesky_solve(*la, gap);
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < k; ++i) out.mu_post[static_cast<std::size_t>(j)] += PtS(i, j) * z[static_cast<std::size_t>(i)];
        }
        Vec col(static_cast<std::size_t>(k));
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < k; ++i) col[static_cast<std::size_t>(i)] = PtS(i, j);
            const Vec x = numerics::cholesky_solve(*la, col);
            for (int r = 0; r < n; ++r) {
                for (int i = 0; i < k; ++i) M(r, j) -= PtS(i, r) * x[static_cast<std::size_t>(i)];
            }
        }
    }
    out.cov_post = cov;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) out.cov_post(i, j) += 0.5 * (M(i, j) + M(j, i));
    }
    out.w = numerics::cholesky_solve(*ls, out.mu_post);
    for (double& v : out.w) v /= delta;
    return out;
}

}  // namespace meridian::portfolio
