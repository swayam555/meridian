// Levenberg-Marquardt, moved from roughvol/src/lm.cpp (namespace rv -> meridian::numerics). The algorithm is unchanged;
// the additions are the finite-difference Jacobian fallback (LmOptions::fd_jacobian, or a callback that leaves J empty).
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/numerics/optim.hpp"

namespace meridian::numerics {

namespace {
double half_sq_norm(const std::vector<double>& r) {
    double s = 0;
    for (double v : r) s += v * v;
    return 0.5 * s;
}

// Residuals and Jacobian at x. Counts every call of f in `evals`.
void eval_with_jacobian(const ResidualFn& f, const Vec& x, Vec& r, Mat& J, bool force_fd, int& evals) {
    J = Mat();
    if (force_fd) {
        f(std::span<const double>(x), r, nullptr);
        ++evals;
    } else {
        f(std::span<const double>(x), r, &J);
        ++evals;
        if (J.rows != 0 || J.cols != 0) return;
    }
    const int n = static_cast<int>(x.size()), m = static_cast<int>(r.size());
    J = Mat(m, n);
    Vec xp(x), rp;
    for (int j = 0; j < n; ++j) {
        const double h = 1e-7 * (1.0 + std::fabs(x[static_cast<std::size_t>(j)]));
        xp[static_cast<std::size_t>(j)] = x[static_cast<std::size_t>(j)] + h;
        f(std::span<const double>(xp), rp, nullptr);
        ++evals;
        if (static_cast<int>(rp.size()) != m) throw std::invalid_argument("LM: residual size changed");
        for (int i = 0; i < m; ++i) J(i, j) = (rp[static_cast<std::size_t>(i)] - r[static_cast<std::size_t>(i)]) / h;
        xp[static_cast<std::size_t>(j)] = x[static_cast<std::size_t>(j)];
    }
}
}  // namespace

LmResult levenberg_marquardt(const ResidualFn& f, std::vector<double> x, const LmOptions& opt) {
    const int n = static_cast<int>(x.size());
    LmResult res{};
    std::vector<double> r;
    Mat J;
    eval_with_jacobian(f, x, r, J, opt.fd_jacobian, res.evaluations);
    if (J.cols != n || J.rows != static_cast<int>(r.size())) throw std::invalid_argument("LM: Jacobian shape mismatch");
    const int m = J.rows;
    double F = half_sq_norm(r);
    auto build = [&](Mat& A, std::vector<double>& g) {
        A = Mat(n, n);
        g.assign(static_cast<std::size_t>(n), 0.0);
        for (int a = 0; a < n; ++a) {
            for (int b = 0; b < n; ++b) {
                double s = 0;
                for (int i = 0; i < m; ++i) s += J(i, a) * J(i, b);
                A(a, b) = s;
            }
            double s = 0;
            for (int i = 0; i < m; ++i) s += J(i, a) * r[static_cast<std::size_t>(i)];
            g[static_cast<std::size_t>(a)] = s;
        }
    };
    Mat A;
    std::vector<double> g;
    build(A, g);
    double amax = 0;
    for (int i = 0; i < n; ++i) amax = std::max(amax, A(i, i));
    double mu = opt.tau * amax, nu = 2.0;
    res.trace.push_back({0, F, mu, x});
    res.reason = "max_iter";
    res.converged = false;
    int iter = 0;
    for (; iter < opt.max_iter; ++iter) {
        double gmax = 0;
        for (double v : g) gmax = std::max(gmax, std::fabs(v));
        if (gmax <= opt.eps_grad) {
            res.converged = true;
            res.reason = "gradient";
            break;
        }
        Mat M = A;
        for (int i = 0; i < n; ++i) M(i, i) += mu;
        std::vector<double> neg_g(g);
        for (double& v : neg_g) v = -v;
        std::vector<double> h;
        bool solved = true;
        try {
            h = qc::solve_cholesky(M, neg_g);
        } catch (const std::runtime_error&) {
            try {
                h = qc::solve_lu(M, neg_g);
            } catch (const std::runtime_error&) {
                solved = false;
            }
        }
        if (!solved) {
            mu *= nu;
            nu *= 2.0;
            continue;
        }
        double hn = 0, xn = 0;
        for (int i = 0; i < n; ++i) {
            hn += h[static_cast<std::size_t>(i)] * h[static_cast<std::size_t>(i)];
            xn += x[static_cast<std::size_t>(i)] * x[static_cast<std::size_t>(i)];
        }
        hn = std::sqrt(hn);
        xn = std::sqrt(xn);
        if (hn <= opt.eps_step * (xn + opt.eps_step)) {
            res.converged = true;
            res.reason = "step";
            break;
        }
        std::vector<double> xnew(x);
        for (int i = 0; i < n; ++i) xnew[static_cast<std::size_t>(i)] += h[static_cast<std::size_t>(i)];
        std::vector<double> rnew;
        double Fnew = 0;
        bool ok = true;
        try {
            f(std::span<const double>(xnew), rnew, nullptr);
            ++res.evaluations;
            Fnew = half_sq_norm(rnew);
            if (!std::isfinite(Fnew)) ok = false;
        } catch (const std::exception&) {
            ++res.evaluations;
            ok = false;
        }
        double rho = -1.0;
        if (ok) {
            double pred = 0;  // 0.5 h^T (mu h - g)
            for (int i = 0; i < n; ++i) {
                pred += h[static_cast<std::size_t>(i)] * (mu * h[static_cast<std::size_t>(i)] - g[static_cast<std::size_t>(i)]);
            }
            pred *= 0.5;
            rho = (F - Fnew) / pred;
        }
        if (ok && rho > 0.0) {
            x = xnew;
            eval_with_jacobian(f, x, r, J, opt.fd_jacobian, res.evaluations);
            F = half_sq_norm(r);
            build(A, g);
            const double t = 2.0 * rho - 1.0;
            mu *= std::max(1.0 / 3.0, 1.0 - t * t * t);
            nu = 2.0;
            res.trace.push_back({iter + 1, F, mu, x});
        } else {
            mu *= nu;
            nu *= 2.0;
        }
    }
    res.x = x;
    res.cost = F;
    res.iterations = iter;
    return res;
}

}  // namespace meridian::numerics
