#include "meridian/portfolio/constraints.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace meridian::portfolio {
namespace {

using numerics::Mat;
using numerics::QpProblem;
using numerics::QpResult;
using numerics::QpStatus;
using numerics::Vec;

constexpr double kInf = std::numeric_limits<double>::infinity();
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

void require(bool ok, const char* what) {
    if (!ok) throw std::invalid_argument(std::string("portfolio: ") + what);
}

// Rows of l <= A x <= u collected one at a time.
struct Rows {
    int nvar;
    std::vector<Vec> a;
    Vec l, u;
    Vec& add(double lo, double hi) {
        a.emplace_back(ix(nvar), 0.0);
        l.push_back(lo);
        u.push_back(hi);
        return a.back();
    }
};

// The same problem for the Goldfarb-Idnani solver, with its multipliers mapped back to the ADMM convention.
bool active_set(const QpProblem& p, QpResult& out) {
    const int n = static_cast<int>(p.q.size()), m = static_cast<int>(p.l.size());
    struct Ref {
        int row;
        double sign;  // ADMM y_row += sign * multiplier
    };
    std::vector<Ref> eq, ineq;
    for (int i = 0; i < m; ++i) {
        const double lo = p.l[ix(i)], hi = p.u[ix(i)];
        if (lo == hi) {
            eq.push_back({i, -1.0});
            continue;
        }
        if (lo > -1e20) ineq.push_back({i, -1.0});
        if (hi < 1e20) ineq.push_back({i, 1.0});
    }
    const int me = static_cast<int>(eq.size()), mi = static_cast<int>(ineq.size());
    Mat CE(me, me > 0 ? n : 0), CI(mi, mi > 0 ? n : 0);
    Vec ce(ix(me)), ci(ix(mi));
    for (int k = 0; k < me; ++k) {
        for (int j = 0; j < n; ++j) CE(k, j) = p.A(eq[ix(k)].row, j);
        ce[ix(k)] = p.l[ix(eq[ix(k)].row)];
    }
    for (int k = 0; k < mi; ++k) {
        const Ref r = ineq[ix(k)];
        const bool upper = r.sign > 0;
        for (int j = 0; j < n; ++j) CI(k, j) = upper ? -p.A(r.row, j) : p.A(r.row, j);
        ci[ix(k)] = upper ? -p.u[ix(r.row)] : p.l[ix(r.row)];
    }
    const QpResult gi = numerics::qp_active_set(p.P, p.q, CE, ce, CI, ci);
    if (gi.status != QpStatus::Solved) return false;
    out = gi;
    out.y.assign(ix(m), 0.0);
    for (int k = 0; k < me; ++k) out.y[ix(eq[ix(k)].row)] += eq[ix(k)].sign * gi.y[ix(k)];
    for (int k = 0; k < mi; ++k) out.y[ix(ineq[ix(k)].row)] += ineq[ix(k)].sign * gi.y[ix(me + k)];
    return true;
}

// Goldfarb-Idnani for the solver wrapper. When P is only positive semidefinite (auxiliary turnover variables, a
// linear programme, a rank-deficient covariance) proximal-point iterations min f(x) + eps/2 |x - x_k|^2 are used;
// their stationarity error on the original problem is eps (x_{k+1} - x_k), which goes to zero.
bool exact_fallback(const QpProblem& p, QpResult& best, double& best_kkt) {
    const int n = static_cast<int>(p.q.size());
    const bool spd = numerics::cholesky(p.P).has_value();
    constexpr double eps = 1e-4;
    QpProblem reg = p;
    if (!spd) {
        for (int i = 0; i < n; ++i) reg.P(i, i) += eps;
    }
    Vec centre(ix(n), 0.0);
    bool found = false;
    for (int it = 0; it < (spd ? 1 : 200); ++it) {
        if (!spd) {
            for (int i = 0; i < n; ++i) reg.q[ix(i)] = p.q[ix(i)] - eps * centre[ix(i)];
        }
        QpResult r;
        if (!active_set(reg, r)) break;
        const double k = numerics::kkt_residual(p, r);
        centre = r.x;
        if (k < best_kkt) {
            best_kkt = k;
            best = std::move(r);
            found = true;
        }
        if (best_kkt < 1e-10) break;
    }
    return found;
}

}  // namespace

QpProblem build_qp(const Mat& P, const Vec& q, const Constraints& c) {
    const int n = static_cast<int>(q.size());
    require(n > 0 && P.rows == n && P.cols == n, "P/q size mismatch");
    require(c.lo.empty() || c.lo.size() == q.size(), "lo has the wrong size");
    require(c.hi.empty() || c.hi.size() == q.size(), "hi has the wrong size");
    require(c.A_eq.rows == static_cast<int>(c.b_eq.size()) && (c.A_eq.rows == 0 || c.A_eq.cols == n),
            "A_eq/b_eq size mismatch");
    require(c.A_ineq.rows == static_cast<int>(c.b_ineq.size()) && (c.A_ineq.rows == 0 || c.A_ineq.cols == n),
            "A_ineq/b_ineq size mismatch");
    const bool turnover = c.max_turnover >= 0;
    require(!turnover || c.w_prev.size() == q.size(), "w_prev has the wrong size");
    const int nvar = turnover ? 2 * n : n;

    Rows rows{nvar, {}, {}, {}};
    if (c.budget) {
        Vec& r = rows.add(c.budget_value, c.budget_value);
        std::fill(r.begin(), r.begin() + n, 1.0);
    }
    if (c.long_only || !c.lo.empty() || !c.hi.empty()) {
        for (int i = 0; i < n; ++i) {
            double lo = c.lo.empty() ? -kInf : c.lo[ix(i)];
            if (c.long_only) lo = std::max(lo, 0.0);
            const double hi = c.hi.empty() ? kInf : c.hi[ix(i)];
            if (lo == -kInf && hi == kInf) continue;
            rows.add(lo, hi)[ix(i)] = 1.0;
        }
    }
    for (int k = 0; k < c.A_eq.rows; ++k) {
        Vec& r = rows.add(c.b_eq[ix(k)], c.b_eq[ix(k)]);
        for (int j = 0; j < n; ++j) r[ix(j)] = c.A_eq(k, j);
    }
    for (int k = 0; k < c.A_ineq.rows; ++k) {
        Vec& r = rows.add(-kInf, c.b_ineq[ix(k)]);
        for (int j = 0; j < n; ++j) r[ix(j)] = c.A_ineq(k, j);
    }
    if (turnover) {
        for (int i = 0; i < n; ++i) {
            Vec& a = rows.add(-kInf, c.w_prev[ix(i)]);  // w - t <= w_prev
            a[ix(i)] = 1.0;
            a[ix(n + i)] = -1.0;
            Vec& b = rows.add(c.w_prev[ix(i)], kInf);  // w + t >= w_prev
            b[ix(i)] = 1.0;
            b[ix(n + i)] = 1.0;
        }
        Vec& r = rows.add(-kInf, c.max_turnover);
        std::fill(r.begin() + n, r.end(), 1.0);
    }

    QpProblem p;
    p.P = Mat(nvar, nvar);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) p.P(i, j) = P(i, j);
    }
    p.q = q;
    p.q.resize(ix(nvar), 0.0);
    const int m = static_cast<int>(rows.l.size());
    p.A = m > 0 ? Mat(m, nvar) : Mat();
    for (int i = 0; i < m; ++i) {
        for (int j = 0; j < nvar; ++j) p.A(i, j) = rows.a[ix(i)][ix(j)];
    }
    p.l = std::move(rows.l);
    p.u = std::move(rows.u);
    return p;
}

namespace detail {

void check_cov(const Mat& cov, const char* who) {
    bool ok = cov.rows > 0 && cov.rows == cov.cols;
    for (const double v : cov.a) ok = ok && std::isfinite(v);
    if (!ok) throw std::invalid_argument(std::string(who) + ": covariance must be square and finite");
}

QpSolve solve_qp(QpProblem p) {
    const int n = static_cast<int>(p.q.size()), m = static_cast<int>(p.l.size());
    double diag = 0.0;
    int count = 0;
    for (int i = 0; i < n; ++i) {
        if (p.P(i, i) > 0) {
            diag += p.P(i, i);
            ++count;
        }
    }
    if (count > 0) {
        const double s = diag / count;
        for (double& v : p.P.a) v /= s;
        for (double& v : p.q) v /= s;
    }
    QpSolve out;
    if (m == 0) {  // stationarity only
        const auto l = numerics::cholesky(p.P);
        if (!l) {
            out.status = QpStatus::NonConvex;
            return out;
        }
        Vec rhs = p.q;
        for (double& v : rhs) v = -v;
        out.x = numerics::cholesky_solve(*l, rhs);
        const Vec px = numerics::matvec(p.P, out.x);
        out.kkt = 0.0;
        for (int j = 0; j < n; ++j) out.kkt = std::max(out.kkt, std::fabs(px[ix(j)] + p.q[ix(j)]));
        out.status = out.kkt < kKktTol ? QpStatus::Solved : QpStatus::SolvedInaccurate;
        return out;
    }
    QpResult r = numerics::qp_admm(p);
    out.status = r.status;
    if (r.status == QpStatus::BadInput || r.status == QpStatus::NonConvex) return out;
    out.kkt = numerics::kkt_residual(p, r);
    out.x = r.x;
    if (r.status == QpStatus::PrimalInfeasible || r.status == QpStatus::DualInfeasible) return out;
    // An unpolished ADMM point is only as good as its tolerances, so sums over many rows (the turnover limit) can
    // drift past 1e-8: prefer the exact solver then, and keep the ADMM point if that fails.
    const bool admm_ok = r.status == QpStatus::Solved && out.kkt < kKktTol;
    if (admm_ok && (r.polished || out.kkt < 1e-11)) return out;
    QpResult gi;
    double k = admm_ok ? out.kkt : kKktTol;
    if (exact_fallback(p, gi, k)) {
        out.x = std::move(gi.x);
        out.kkt = k;
        out.status = QpStatus::Solved;
        out.used_active_set = true;
        return out;
    }
    if (admm_ok) return out;
    if (out.status == QpStatus::Solved) out.status = QpStatus::SolvedInaccurate;
    return out;
}

Solution solve_weights(const Mat& P, const Vec& q, const Constraints& c) {
    const std::size_t n = q.size();
    const auto finish = [n](QpSolve s) {
        Solution out;
        out.status = s.status;
        out.kkt = s.kkt;
        if (s.status == QpStatus::Solved || s.status == QpStatus::SolvedInaccurate) {
            s.x.resize(n);
            out.w = std::move(s.x);
        }
        return out;
    };
    if (c.max_turnover < 0) return finish(solve_qp(build_qp(P, q, c)));
    require(c.w_prev.size() == n, "w_prev has the wrong size");
    Constraints relaxed = c;
    relaxed.max_turnover = -1;
    const QpProblem base = build_qp(P, q, relaxed);
    // Without turnover the problem may be unbounded or singular; only a verified solution is used.
    Solution s = finish(solve_qp(base));
    if (s.status == QpStatus::Solved) {
        double traded = 0.0;
        for (std::size_t i = 0; i < n; ++i) traded += std::fabs(s.w[i] - c.w_prev[i]);
        if (traded <= c.max_turnover) return s;
    }
    const auto excess = [&](const Solution& r) {
        double t = 0.0;
        for (std::size_t i = 0; i < r.w.size(); ++i) t += std::fabs(r.w[i] - c.w_prev[i]);
        return t - c.max_turnover;
    };
    s = finish(solve_qp(build_qp(P, q, c)));
    // ADMM errors add up over the 2n+1 turnover rows: tighten the limit by the excess seen and solve once more.
    double shrink = 0.0;
    for (int round = 0; round < 3 && !s.w.empty() && excess(s) > 1e-10; ++round) {
        Constraints tight = c;
        shrink += 3.0 * excess(s);
        tight.max_turnover = std::max(0.0, c.max_turnover - shrink);
        Solution t = finish(solve_qp(build_qp(P, q, tight)));
        if (t.w.empty()) break;
        s = std::move(t);
    }
    return s;
}

}  // namespace detail
}  // namespace meridian::portfolio
