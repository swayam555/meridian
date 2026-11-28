// Max Sharpe by homogenisation. y = kappa w with (mu - rf)'y = 1; the budget 1'w = b gives kappa = 1'y / b, so kappa
// is eliminated and the quadratic term stays the (positive definite) covariance. A constraint a'w <= beta becomes
// a'y - beta kappa <= 0.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/portfolio/markowitz.hpp"

namespace meridian::portfolio {
namespace {

using numerics::Mat;
using numerics::QpProblem;
using numerics::QpStatus;
using numerics::Vec;

constexpr double kInf = std::numeric_limits<double>::infinity();
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

// e is the excess return scaled to unit infinity norm.
QpProblem homogenise(const Mat& cov, const Vec& e, const Constraints& c, bool turnover) {
    const int n = cov.rows, nvar = turnover ? 2 * n : n;
    const double b = c.budget_value;
    std::vector<Vec> rows;
    Vec l, u;
    const auto add = [&](double lo, double hi) -> Vec& {
        rows.emplace_back(ix(nvar), 0.0);
        l.push_back(lo);
        u.push_back(hi);
        return rows.back();
    };
    // Row  sum_j a_j y_j - beta kappa  in [lo, hi], with kappa = 1'y / b.
    const auto homog = [&](const auto& coeff, double beta, double lo, double hi) {
        Vec& r = add(lo, hi);
        for (int j = 0; j < n; ++j) r[ix(j)] = coeff(j) - beta / b;
    };
    {
        Vec& r = add(1.0, 1.0);
        std::copy(e.begin(), e.end(), r.begin());
    }
    homog([](int) { return 1.0; }, 0.0, 0.0, kInf);  // kappa >= 0
    for (int i = 0; i < n; ++i) {
        const auto unit = [i](int j) { return i == j ? 1.0 : 0.0; };
        double lo = c.lo.empty() ? -kInf : c.lo[ix(i)];
        if (c.long_only) lo = std::max(lo, 0.0);
        const double hi = c.hi.empty() ? kInf : c.hi[ix(i)];
        if (lo != -kInf) homog(unit, lo, 0.0, kInf);
        if (hi != kInf) homog(unit, hi, -kInf, 0.0);
    }
    for (int k = 0; k < c.A_eq.rows; ++k) homog([&](int j) { return c.A_eq(k, j); }, c.b_eq[ix(k)], 0.0, 0.0);
    for (int k = 0; k < c.A_ineq.rows; ++k) homog([&](int j) { return c.A_ineq(k, j); }, c.b_ineq[ix(k)], -kInf, 0.0);
    if (turnover) {
        for (int i = 0; i < n; ++i) {
            for (const double sign : {-1.0, 1.0}) {  // y_i -/+ t_i - w_prev_i kappa  <= / >= 0
                Vec& r = add(sign < 0 ? -kInf : 0.0, sign < 0 ? 0.0 : kInf);
                for (int j = 0; j < n; ++j) r[ix(j)] = (i == j ? 1.0 : 0.0) - c.w_prev[ix(i)] / b;
                r[ix(n + i)] = sign;
            }
        }
        Vec& r = add(-kInf, 0.0);  // sum t - T kappa <= 0
        for (int j = 0; j < n; ++j) r[ix(j)] = -c.max_turnover / b;
        std::fill(r.begin() + n, r.end(), 1.0);
    }
    QpProblem p;
    p.P = Mat(nvar, nvar);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) p.P(i, j) = cov(i, j);
    }
    p.q.assign(ix(nvar), 0.0);
    p.A = Mat(static_cast<int>(rows.size()), nvar);
    for (int i = 0; i < p.A.rows; ++i) {
        for (int j = 0; j < nvar; ++j) p.A(i, j) = rows[ix(i)][ix(j)];
    }
    p.l = std::move(l);
    p.u = std::move(u);
    return p;
}

Solution recover(const detail::QpSolve& s, int n, double budget) {
    Solution out;
    out.status = s.status;
    out.kkt = s.kkt;
    if (s.status != QpStatus::Solved && s.status != QpStatus::SolvedInaccurate) return out;
    double sum = 0.0, size = 0.0;
    for (int i = 0; i < n; ++i) {
        sum += s.x[ix(i)];
        size += std::fabs(s.x[ix(i)]);
    }
    if (!(sum > 1e-9 * size)) {  // kappa = 0: only reachable with unbounded leverage
        out.status = QpStatus::DualInfeasible;
        return out;
    }
    out.w.assign(s.x.begin(), s.x.begin() + n);
    for (double& v : out.w) v *= budget / sum;
    return out;
}

}  // namespace

Solution max_sharpe(const Vec& mu, const Mat& cov, double rf, const Constraints& c) {
    detail::check_cov(cov, "max_sharpe");
    const int n = cov.rows;
    if (static_cast<int>(mu.size()) != n) throw std::invalid_argument("max_sharpe: mu has the wrong size");
    if (!c.budget || !(c.budget_value > 0)) throw std::invalid_argument("max_sharpe: needs a positive budget");
    (void)build_qp(cov, mu, c);  // validates the sizes of the constraint data
    Vec e = mu;
    for (double& v : e) v -= rf;
    const double scale = numerics::norm_inf(e);
    if (!(scale > 0)) {
        Solution none;
        none.status = QpStatus::PrimalInfeasible;
        return none;
    }
    for (double& v : e) v /= scale;

    Solution out = recover(detail::solve_qp(homogenise(cov, e, c, false)), n, c.budget_value);
    if (c.max_turnover >= 0) {
        double traded = 0.0;
        for (std::size_t i = 0; i < out.w.size(); ++i) traded += std::fabs(out.w[i] - c.w_prev[i]);
        if (out.status != QpStatus::Solved || traded > c.max_turnover)
            out = recover(detail::solve_qp(homogenise(cov, e, c, true)), n, c.budget_value);
    }
    if (!out.w.empty()) {
        out.exp_ret = numerics::dot(mu, out.w);
        out.vol = std::sqrt(std::max(0.0, numerics::dot(out.w, numerics::matvec(cov, out.w))));
    }
    return out;
}

}  // namespace meridian::portfolio
