// Dense re-implementation of the OSQP algorithm (Stellato et al. 2020): Ruiz scaling, LDLT of the quasi-definite KKT
// matrix, relaxed ADMM, adaptive rho, infeasibility certificates and active-set polish.
#include <algorithm>
#include <cmath>
#include <limits>

#include "meridian/numerics/eigen.hpp"
#include "meridian/numerics/qp.hpp"

namespace meridian::numerics {

namespace {

constexpr double kInfBound = 1e20;
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kEpsInfeas = 1e-5;  // OSQP eps_prim_inf / eps_dual_inf (default 1e-4, tightened for eps_abs = 1e-9)
constexpr int kCheckInterval = 5;

inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

Vec mat_t_vec(const Mat& a, std::span<const double> y) {  // A' y
    Vec r(ix(a.cols), 0.0);
    for (int i = 0; i < a.rows; ++i) {
        const double yi = y[ix(i)];
        if (yi == 0.0) continue;
        for (int j = 0; j < a.cols; ++j) r[ix(j)] += a(i, j) * yi;
    }
    return r;
}

double clip_scaling(double v) { return v < 1e-4 ? 1.0 : std::min(v, 1e4); }

// The problem with infinite bounds normalised to +-inf and P symmetrised.
struct Prob {
    Mat P, A;
    Vec q, l, u;
    int n = 0, m = 0;
};

bool normalise(const QpProblem& in, Prob& out) {
    out.n = static_cast<int>(in.q.size());
    out.m = static_cast<int>(in.l.size());
    const int n = out.n, m = out.m;
    if (n == 0 || in.P.rows != n || in.P.cols != n || in.u.size() != in.l.size()) return false;
    if (m == 0 ? (in.A.rows != 0) : (in.A.rows != m || in.A.cols != n)) return false;
    out.P = Mat(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            out.P(i, j) = 0.5 * (in.P(i, j) + in.P(j, i));
            if (!std::isfinite(out.P(i, j))) return false;
        }
    }
    out.A = m == 0 ? Mat(0, n) : in.A;
    for (double v : out.A.a) {
        if (!std::isfinite(v)) return false;
    }
    for (double v : in.q) {
        if (!std::isfinite(v)) return false;
    }
    out.q = in.q;
    out.l.resize(ix(m));
    out.u.resize(ix(m));
    for (int i = 0; i < m; ++i) {
        double lo = in.l[ix(i)], hi = in.u[ix(i)];
        if (std::isnan(lo) || std::isnan(hi)) return false;
        if (lo <= -kInfBound) lo = -kInf;
        if (hi >= kInfBound) hi = kInf;
        if (lo >= kInfBound || hi <= -kInfBound || lo > hi) return false;
        out.l[ix(i)] = lo;
        out.u[ix(i)] = hi;
    }
    return true;
}

struct Scaling {
    Vec D, E;
    double c = 1.0;
};

// Ruiz equilibration of [P A'; A 0] plus cost scaling; modifies p in place and returns the factors.
Scaling ruiz(Prob& p, int iters) {
    const int n = p.n, m = p.m;
    Scaling s{Vec(ix(n), 1.0), Vec(ix(m), 1.0), 1.0};
    for (int it = 0; it < iters; ++it) {
        Vec d(ix(n), 1.0), e(ix(m), 1.0);
        for (int j = 0; j < n; ++j) {
            double nrm = 0;
            for (int i = 0; i < n; ++i) nrm = std::max(nrm, std::fabs(p.P(i, j)));
            for (int i = 0; i < m; ++i) nrm = std::max(nrm, std::fabs(p.A(i, j)));
            d[ix(j)] = 1.0 / std::sqrt(clip_scaling(nrm));
        }
        for (int i = 0; i < m; ++i) {
            double nrm = 0;
            for (int j = 0; j < n; ++j) nrm = std::max(nrm, std::fabs(p.A(i, j)));
            e[ix(i)] = 1.0 / std::sqrt(clip_scaling(nrm));
        }
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) p.P(i, j) *= d[ix(i)] * d[ix(j)];
        }
        for (int i = 0; i < m; ++i) {
            for (int j = 0; j < n; ++j) p.A(i, j) *= e[ix(i)] * d[ix(j)];
        }
        for (int j = 0; j < n; ++j) {
            p.q[ix(j)] *= d[ix(j)];
            s.D[ix(j)] *= d[ix(j)];
        }
        for (int i = 0; i < m; ++i) s.E[ix(i)] *= e[ix(i)];
        double mean_p = 0, qn = 0;
        for (int j = 0; j < n; ++j) {
            double nrm = 0;
            for (int i = 0; i < n; ++i) nrm = std::max(nrm, std::fabs(p.P(i, j)));
            mean_p += nrm / n;
            qn = std::max(qn, std::fabs(p.q[ix(j)]));
        }
        const double ct = 1.0 / clip_scaling(std::max(mean_p, qn));
        for (double& v : p.P.a) v *= ct;
        for (double& v : p.q) v *= ct;
        s.c *= ct;
    }
    for (int i = 0; i < m; ++i) {
        p.l[ix(i)] *= s.E[ix(i)];
        p.u[ix(i)] *= s.E[ix(i)];
    }
    return s;
}

Vec make_rho_vec(const Prob& sp, const QpSettings& st, double rho) {
    Vec r(ix(sp.m));
    for (int i = 0; i < sp.m; ++i) {
        const double lo = sp.l[ix(i)], hi = sp.u[ix(i)];
        if (lo == -kInf && hi == kInf) r[ix(i)] = 1e-6;
        else if (hi - lo < 1e-4) r[ix(i)] = rho * st.eq_rho_scale;
        else r[ix(i)] = rho;
    }
    return r;
}

Ldlt factor_kkt(const Prob& sp, double sigma, const Vec& rho_vec) {
    const int n = sp.n, m = sp.m;
    Mat k(n + m, n + m);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) k(i, j) = sp.P(i, j);
        k(i, i) += sigma;
    }
    for (int i = 0; i < m; ++i) {
        for (int j = 0; j < n; ++j) k(n + i, j) = sp.A(i, j);
        k(n + i, n + i) = -1.0 / rho_vec[ix(i)];
    }
    return ldlt(k);
}

// Residual statistics of an unscaled iterate against the original problem.
struct Residuals {
    double prim, dual, ax_n, z_n, px_n, aty_n, q_n;
    [[nodiscard]] double eps_prim(const QpSettings& s) const { return s.eps_abs + s.eps_rel * std::max(ax_n, z_n); }
    [[nodiscard]] double eps_dual(const QpSettings& s) const {
        return s.eps_abs + s.eps_rel * std::max({px_n, aty_n, q_n});
    }
};

Residuals residuals(const Prob& p, std::span<const double> x, std::span<const double> z, std::span<const double> y) {
    const Vec ax = matvec(p.A, x), px = matvec(p.P, x), aty = mat_t_vec(p.A, y);
    Vec rp(ix(p.m)), rd(ix(p.n));
    for (int i = 0; i < p.m; ++i) rp[ix(i)] = ax[ix(i)] - z[ix(i)];
    for (int j = 0; j < p.n; ++j) rd[ix(j)] = px[ix(j)] + p.q[ix(j)] + aty[ix(j)];
    return {norm_inf(rp), norm_inf(rd), norm_inf(ax), norm_inf(z), norm_inf(px), norm_inf(aty), norm_inf(p.q)};
}

double objective(const Prob& p, std::span<const double> x) {
    return 0.5 * dot(x, matvec(p.P, x)) + dot(p.q, x);
}

double kkt_of(const Prob& p, std::span<const double> x, std::span<const double> y) {
    QpProblem qp{p.P, p.q, p.A, p.l, p.u};
    QpResult r;
    r.x.assign(x.begin(), x.end());
    r.y.assign(y.begin(), y.end());
    return kkt_residual(qp, r);
}

bool primal_infeasible(const Prob& p, std::span<const double> dy) {
    const double nd = norm_inf(dy);
    if (!(nd > 1e-12)) return false;
    const double tol = kEpsInfeas * nd;
    if (norm_inf(mat_t_vec(p.A, dy)) > tol) return false;
    double s = 0;
    for (int i = 0; i < p.m; ++i) {
        const double d = dy[ix(i)];
        if (d > 0) {
            if (p.u[ix(i)] == kInf) {
                if (d > tol) return false;
            } else s += p.u[ix(i)] * d;
        } else if (d < 0) {
            if (p.l[ix(i)] == -kInf) {
                if (-d > tol) return false;
            } else s += p.l[ix(i)] * d;
        }
    }
    return s <= -tol;
}

bool dual_infeasible(const Prob& p, std::span<const double> dx) {
    const double nd = norm_inf(dx);
    if (!(nd > 1e-12)) return false;
    const double tol = kEpsInfeas * nd;
    if (norm_inf(matvec(p.P, dx)) > tol || dot(p.q, dx) > -tol) return false;
    const Vec adx = matvec(p.A, dx);
    for (int i = 0; i < p.m; ++i) {
        const bool lo_inf = p.l[ix(i)] == -kInf, hi_inf = p.u[ix(i)] == kInf;
        const double v = adx[ix(i)];
        if (!lo_inf && !hi_inf) {
            if (std::fabs(v) > tol) return false;
        } else if (!lo_inf) {
            if (v < -tol) return false;
        } else if (!hi_inf) {
            if (v > tol) return false;
        }
    }
    return true;
}

// Polish in the scaled space; on success overwrites the unscaled (x, y).
bool polish(const Prob& orig, const Prob& sp, const Scaling& sc, const Vec& zs, const Vec& ys, Vec& x, Vec& y) {
    const int n = sp.n, m = sp.m;
    std::vector<int> act;
    Vec b;
    for (int i = 0; i < m; ++i) {
        const double lo = sp.l[ix(i)], hi = sp.u[ix(i)], z = zs[ix(i)], yi = ys[ix(i)];
        if (lo == hi || z - lo < -yi) {
            act.push_back(i);
            b.push_back(lo);
        } else if (hi - z < yi) {
            act.push_back(i);
            b.push_back(hi);
        }
    }
    const int na = static_cast<int>(act.size());
    constexpr double delta = 1e-6;
    Mat kt(n + na, n + na), kx(n + na, n + na);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) kx(i, j) = kt(i, j) = sp.P(i, j);
        kt(i, i) += delta;
    }
    for (int a = 0; a < na; ++a) {
        for (int j = 0; j < n; ++j) kx(n + a, j) = kt(n + a, j) = sp.A(act[ix(a)], j);
        kt(n + a, n + a) = -delta;
    }
    for (int a = 0; a < na; ++a) {
        for (int j = 0; j < n; ++j) kx(j, n + a) = kt(j, n + a) = kt(n + a, j);
    }
    const Ldlt f = ldlt(kt);
    if (!f.ok) return false;
    Vec rhs(ix(n + na));
    for (int j = 0; j < n; ++j) rhs[ix(j)] = -sp.q[ix(j)];
    for (int a = 0; a < na; ++a) rhs[ix(n + a)] = b[ix(a)];
    Vec s = ldlt_solve(f, rhs);
    for (int step = 0; step < 3; ++step) {  // iterative refinement against the unregularised KKT matrix
        Vec r = matvec(kx, s);
        for (std::size_t i = 0; i < r.size(); ++i) r[i] = rhs[i] - r[i];
        const Vec ds = ldlt_solve(f, r);
        for (std::size_t i = 0; i < s.size(); ++i) s[i] += ds[i];
    }
    Vec xs(s.begin(), s.begin() + n), yfull(ix(m), 0.0);
    for (int a = 0; a < na; ++a) yfull[ix(act[ix(a)])] = s[ix(n + a)];
    Vec xu(ix(n)), yu(ix(m));
    for (int j = 0; j < n; ++j) xu[ix(j)] = sc.D[ix(j)] * xs[ix(j)];
    for (int i = 0; i < m; ++i) yu[ix(i)] = sc.E[ix(i)] * yfull[ix(i)] / sc.c;
    for (double v : xu) {
        if (!std::isfinite(v)) return false;
    }
    const Vec ax = matvec(orig.A, xu);
    double viol = 0;
    for (int i = 0; i < m; ++i) {
        viol = std::max({viol, orig.l[ix(i)] - ax[ix(i)], ax[ix(i)] - orig.u[ix(i)]});
    }
    if (viol > 1e-9 * std::max(1.0, norm_inf(ax))) return false;
    // With more active rows than variables (degenerate vertex) the multipliers of the reduced system are not unique
    // and may have the wrong sign. The polished x is still the exact vertex, so then keep the ADMM multipliers.
    const double k_admm = kkt_of(orig, x, y), k_both = kkt_of(orig, xu, yu), k_x_only = kkt_of(orig, xu, y);
    if (k_both <= k_x_only && k_both <= std::max(k_admm, 1e-9)) {
        x = std::move(xu);
        y = std::move(yu);
        return true;
    }
    if (k_x_only <= std::max(k_admm, 1e-9)) {
        x = std::move(xu);
        return true;
    }
    return false;
}

}  // namespace

double kkt_residual(const QpProblem& p, const QpResult& r) {
    const int n = static_cast<int>(p.q.size()), m = static_cast<int>(p.l.size());
    if (static_cast<int>(r.x.size()) != n || static_cast<int>(r.y.size()) != m) return kInf;
    Prob pr;
    if (!normalise(p, pr)) return kInf;
    const Vec ax = matvec(pr.A, r.x), px = matvec(pr.P, r.x), aty = mat_t_vec(pr.A, r.y);
    double prim = 0, comp = 0;
    for (int i = 0; i < m; ++i) {
        const double a = ax[ix(i)], yi = r.y[ix(i)];
        prim = std::max({prim, pr.l[ix(i)] - a, a - pr.u[ix(i)]});
        if (yi > 0) comp = std::max(comp, pr.u[ix(i)] == kInf ? yi : yi * std::fabs(pr.u[ix(i)] - a));
        else if (yi < 0) comp = std::max(comp, pr.l[ix(i)] == -kInf ? -yi : -yi * std::fabs(a - pr.l[ix(i)]));
    }
    double dual = 0;
    for (int j = 0; j < n; ++j) dual = std::max(dual, std::fabs(px[ix(j)] + pr.q[ix(j)] + aty[ix(j)]));
    return std::max({prim, dual, comp});
}

QpResult qp_admm(const QpProblem& problem, const QpSettings& st) {
    QpResult res;
    Prob orig;
    if (!normalise(problem, orig) || !(st.rho > 0) || !(st.sigma > 0) || !(st.alpha > 0 && st.alpha < 2) ||
        st.max_iter < 1) {
        res.status = QpStatus::BadInput;
        return res;
    }
    const int n = orig.n, m = orig.m;
    res.x.assign(ix(n), 0.0);
    res.y.assign(ix(m), 0.0);
    {  // convexity: smallest eigenvalue of P against 1e-10 ||P||
        const SymEig e = sym_eigen(orig.P, 1e-12, 60);
        const double nrm = std::max(std::fabs(e.values.front()), std::fabs(e.values.back()));
        if (e.values.front() < -1e-10 * nrm) {
            res.status = QpStatus::NonConvex;
            return res;
        }
    }
    Prob sp = orig;
    Scaling sc{Vec(ix(n), 1.0), Vec(ix(m), 1.0), 1.0};
    if (st.scaling) sc = ruiz(sp, st.scaling_iters);
    double rho = st.rho;
    Vec rho_vec = make_rho_vec(sp, st, rho);
    Ldlt kkt = factor_kkt(sp, st.sigma, rho_vec);
    if (!kkt.ok) {
        res.status = QpStatus::BadInput;
        return res;
    }
    Vec x(ix(n), 0.0), z(ix(m), 0.0), y(ix(m), 0.0), rhs(ix(n + m));
    Vec xu(ix(n)), zu(ix(m)), yu(ix(m));
    const auto unscale = [&](const Vec& xs, const Vec& zs, const Vec& ys) {
        for (int j = 0; j < n; ++j) xu[ix(j)] = sc.D[ix(j)] * xs[ix(j)];
        for (int i = 0; i < m; ++i) {
            zu[ix(i)] = zs[ix(i)] / sc.E[ix(i)];
            yu[ix(i)] = sc.E[ix(i)] * ys[ix(i)] / sc.c;
        }
    };
    const double alpha = st.alpha;
    bool solved = false, inaccurate = false;
    int iter = 0;
    Residuals last{};
    for (; iter < st.max_iter; ++iter) {
        for (int j = 0; j < n; ++j) rhs[ix(j)] = st.sigma * x[ix(j)] - sp.q[ix(j)];
        for (int i = 0; i < m; ++i) rhs[ix(n + i)] = z[ix(i)] - y[ix(i)] / rho_vec[ix(i)];
        const Vec sol = ldlt_solve(kkt, rhs);
        Vec xn(ix(n)), zn(ix(m)), yn(ix(m));
        for (int j = 0; j < n; ++j) xn[ix(j)] = alpha * sol[ix(j)] + (1.0 - alpha) * x[ix(j)];
        for (int i = 0; i < m; ++i) {
            const double zt = z[ix(i)] + (sol[ix(n + i)] - y[ix(i)]) / rho_vec[ix(i)];
            const double zr = alpha * zt + (1.0 - alpha) * z[ix(i)];
            zn[ix(i)] = std::clamp(zr + y[ix(i)] / rho_vec[ix(i)], sp.l[ix(i)], sp.u[ix(i)]);
            yn[ix(i)] = y[ix(i)] + rho_vec[ix(i)] * (zr - zn[ix(i)]);
        }
        const bool check = (iter + 1) % kCheckInterval == 0 || iter + 1 == st.max_iter;
        const bool adapt = st.adaptive_rho && (iter + 1) % st.adaptive_rho_interval == 0;
        Vec dx(ix(n)), dy(ix(m));
        if (check) {
            for (int j = 0; j < n; ++j) dx[ix(j)] = sc.D[ix(j)] * (xn[ix(j)] - x[ix(j)]);
            for (int i = 0; i < m; ++i) dy[ix(i)] = sc.E[ix(i)] * (yn[ix(i)] - y[ix(i)]) / sc.c;
        }
        x = std::move(xn);
        z = std::move(zn);
        y = std::move(yn);
        if (!check && !adapt) continue;
        unscale(x, z, y);
        last = residuals(orig, xu, zu, yu);
        if (check) {
            if (last.prim <= last.eps_prim(st) && last.dual <= last.eps_dual(st)) {
                solved = true;
                ++iter;
                break;
            }
            if (m > 0 && primal_infeasible(orig, dy)) {
                res.status = QpStatus::PrimalInfeasible;
                res.iters = iter + 1;
                res.x = xu;
                res.y = yu;
                return res;
            }
            if (dual_infeasible(orig, dx)) {
                res.status = QpStatus::DualInfeasible;
                res.iters = iter + 1;
                res.x = xu;
                res.y = yu;
                return res;
            }
        }
        if (adapt && m > 0) {
            const double pn = last.prim / std::max({last.ax_n, last.z_n, 1e-10});
            const double dn = last.dual / std::max({last.px_n, last.aty_n, last.q_n, 1e-10});
            if (pn > 0 && dn > 0 && std::isfinite(pn) && std::isfinite(dn)) {
                const double rn = std::clamp(rho * std::sqrt(pn / dn), 1e-6, 1e6);
                if (rn > 5.0 * rho || rn < rho / 5.0) {
                    rho = rn;
                    rho_vec = make_rho_vec(sp, st, rho);
                    kkt = factor_kkt(sp, st.sigma, rho_vec);
                    if (!kkt.ok) {
                        res.status = QpStatus::BadInput;
                        return res;
                    }
                }
            }
        }
    }
    unscale(x, z, y);
    last = residuals(orig, xu, zu, yu);
    if (!solved) {
        inaccurate = last.prim <= 10.0 * last.eps_prim(st) && last.dual <= 10.0 * last.eps_dual(st);
    }
    res.iters = iter;
    res.x = xu;
    res.y = yu;
    res.status = solved ? QpStatus::Solved : (inaccurate ? QpStatus::SolvedInaccurate : QpStatus::MaxIter);
    if (solved && st.polish && m > 0) {
        Vec xp = res.x, yp = res.y;
        if (polish(orig, sp, sc, z, y, xp, yp)) {
            res.x = std::move(xp);
            res.y = std::move(yp);
            res.polished = true;
        }
    }
    res.obj = objective(orig, res.x);
    if (res.polished) {
        const Vec ax = matvec(orig.A, res.x);
        double viol = 0;
        for (int i = 0; i < m; ++i) viol = std::max({viol, orig.l[ix(i)] - ax[ix(i)], ax[ix(i)] - orig.u[ix(i)]});
        res.prim_res = viol;
        const Vec px = matvec(orig.P, res.x), aty = mat_t_vec(orig.A, res.y);
        double dres = 0;
        for (int j = 0; j < n; ++j) dres = std::max(dres, std::fabs(px[ix(j)] + orig.q[ix(j)] + aty[ix(j)]));
        res.dual_res = dres;
    } else {
        res.prim_res = last.prim;
        res.dual_res = last.dual;
    }
    return res;
}

}  // namespace meridian::numerics
