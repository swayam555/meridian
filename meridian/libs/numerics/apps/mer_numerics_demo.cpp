// mer_numerics_demo qp|eig|lm [--n=N] [--m=M] [--seed=S]
//   qp : the quadprog example, then a random strictly convex QP solved by ADMM+polish and by the active set.
//   eig: Jacobi eigendecomposition of a random symmetric matrix (residual, orthogonality, sweeps).
//   lm : Levenberg-Marquardt on Rosenbrock and an exponential fit, with the accepted-step trace.
#include <qc/cli.hpp>
#include <qc/rng.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "meridian/numerics/eigen.hpp"
#include "meridian/numerics/optim.hpp"
#include "meridian/numerics/qp.hpp"

using namespace meridian::numerics;

namespace {
constexpr std::uint16_t kPurposeDemo = 11;  // arbitrary demo purpose tag

const char* status_name(QpStatus s) {
    switch (s) {
        case QpStatus::Solved: return "Solved";
        case QpStatus::SolvedInaccurate: return "SolvedInaccurate";
        case QpStatus::PrimalInfeasible: return "PrimalInfeasible";
        case QpStatus::DualInfeasible: return "DualInfeasible";
        case QpStatus::MaxIter: return "MaxIter";
        case QpStatus::NonConvex: return "NonConvex";
        case QpStatus::BadInput: return "BadInput";
    }
    return "?";
}

void print_vec(const char* name, const Vec& v) {
    std::printf("  %s = [", name);
    for (std::size_t i = 0; i < v.size(); ++i) std::printf("%s% .10g", i ? ", " : "", v[i]);
    std::printf(" ]\n");
}

int run_qp(const qc::Args& a) {
    constexpr double kInf = std::numeric_limits<double>::infinity();
    std::printf("== quadprog example: min 1/2 x'x - 5 x2 s.t. -4x1-3x2>=-8, 2x1+x2>=2, -2x2+x3>=0\n");
    Mat G = Mat::identity(3), CI(3, 3);
    const double rows[9] = {-4, -3, 0, 2, 1, 0, 0, -2, 1};
    std::copy(rows, rows + 9, CI.a.begin());
    const Vec g = {0, -5, 0}, ci = {-8, 2, 0};
    const auto as = qp_active_set(G, g, Mat(), {}, CI, ci);
    std::printf("active set: %s, obj % .12g (exact -50/21 = % .12g)\n", status_name(as.status), as.obj, -50.0 / 21);
    print_vec("x", as.x);
    print_vec("multipliers", as.y);
    const auto ad = qp_admm({G, g, CI, ci, Vec(3, kInf)});
    std::printf("ADMM: %s, %d iterations, polished=%d, obj % .12g\n", status_name(ad.status), ad.iters, ad.polished ? 1 : 0, ad.obj);
    print_vec("x", ad.x);

    const int n = static_cast<int>(a.get_int("n", 10)), m = static_cast<int>(a.get_int("m", 15));
    qc::RngStream rng(static_cast<std::uint64_t>(a.get_int("seed", 1)), 0, kPurposeDemo);
    Mat M(n, n), A(m, n);
    for (double& v : M.a) v = rng.normal();
    for (double& v : A.a) v = rng.normal();
    Mat P = matmul(transpose(M), M);
    Vec q(static_cast<std::size_t>(n)), x0(static_cast<std::size_t>(n)), l(static_cast<std::size_t>(m)), u(static_cast<std::size_t>(m), kInf);
    for (int i = 0; i < n; ++i) {
        P(i, i) += 0.1;
        q[static_cast<std::size_t>(i)] = rng.normal();
        x0[static_cast<std::size_t>(i)] = rng.normal();
    }
    const Vec ax = matvec(A, x0);
    for (int i = 0; i < m; ++i) l[static_cast<std::size_t>(i)] = ax[static_cast<std::size_t>(i)] - rng.exponential();
    const QpProblem prob{P, q, A, l, u};
    const auto r1 = qp_admm(prob);
    const auto r2 = qp_active_set(P, q, Mat(), {}, A, l);
    double dx = 0;
    for (int i = 0; i < n; ++i) dx = std::max(dx, std::fabs(r1.x[static_cast<std::size_t>(i)] - r2.x[static_cast<std::size_t>(i)]));
    std::printf("== random QP n=%d m=%d\nADMM %s (%d it, polished=%d, kkt %.2e)  active set %s (%d it)  max|dx| %.2e  obj %.10g vs %.10g\n",
                n, m, status_name(r1.status), r1.iters, r1.polished ? 1 : 0, kkt_residual(prob, r1), status_name(r2.status),
                r2.iters, dx, r1.obj, r2.obj);
    return 0;
}

int run_eig(const qc::Args& a) {
    const int n = static_cast<int>(a.get_int("n", 6));
    qc::RngStream rng(static_cast<std::uint64_t>(a.get_int("seed", 1)), 0, kPurposeDemo);
    Mat A(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j <= i; ++j) A(i, j) = A(j, i) = rng.normal();
    }
    const SymEig e = sym_eigen(A);
    print_vec("eigenvalues", e.values);
    Mat vl(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) vl(i, j) = e.vectors(i, j) * e.values[static_cast<std::size_t>(j)];
    }
    const Mat av = matmul(A, e.vectors), vtv = matmul(transpose(e.vectors), e.vectors);
    double res = 0, orth = 0;
    for (std::size_t i = 0; i < av.a.size(); ++i) res = std::max(res, std::fabs(av.a[i] - vl.a[i]));
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) orth = std::max(orth, std::fabs(vtv(i, j) - (i == j ? 1.0 : 0.0)));
    }
    std::printf("sweeps %d, max|AV - V L| %.2e, max|V'V - I| %.2e\n", e.sweeps, res, orth);
    return 0;
}

int run_lm() {
    const ResidualFn rosen = [](std::span<const double> x, Vec& r, Mat* J) {
        r = {10.0 * (x[1] - x[0] * x[0]), 1.0 - x[0]};
        if (J) {
            *J = Mat(2, 2);
            (*J)(0, 0) = -20.0 * x[0];
            (*J)(0, 1) = 10.0;
            (*J)(1, 0) = -1.0;
        }
    };
    LmOptions o;
    o.max_iter = 200;
    const auto r = levenberg_marquardt(rosen, {-1.2, 1.0}, o);
    std::printf("Rosenbrock from (-1.2, 1): %s after %d iterations, %d evaluations, cost %.3e\n", r.reason.c_str(), r.iterations, r.evaluations, r.cost);
    for (const auto& t : r.trace) std::printf("  iter %3d  cost %.6e  mu %.3e  x = (% .8f, % .8f)\n", t.iter, t.cost, t.mu, t.x[0], t.x[1]);
    o.fd_jacobian = true;
    const auto f = levenberg_marquardt(rosen, {-1.2, 1.0}, o);
    std::printf("same with a finite-difference Jacobian: x = (% .8f, % .8f), %d evaluations\n", f.x[0], f.x[1], f.evaluations);
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: mer_numerics_demo qp|eig|lm [--n=N] [--m=M] [--seed=S]\n");
        return 2;
    }
    const std::string mode = argv[1];
    try {
        const qc::Args args(argc - 1, argv + 1, {"n", "m", "seed"});
        if (mode == "qp") return run_qp(args);
        if (mode == "eig") return run_eig(args);
        if (mode == "lm") return run_lm();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "error: %s\n", ex.what());
        return 2;
    }
    std::fprintf(stderr, "unknown mode '%s' (use qp, eig or lm)\n", mode.c_str());
    return 2;
}
