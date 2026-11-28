#include "meridian/portfolio/markowitz.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::portfolio {
namespace {

using numerics::Mat;
using numerics::QpStatus;
using numerics::Vec;

double volatility(const Mat& cov, const Vec& w) {
    return std::sqrt(std::max(0.0, numerics::dot(w, numerics::matvec(cov, w))));
}

void fill_stats(Solution& s, const Mat& cov, const Vec* mu) {
    if (s.w.empty()) return;
    s.vol = volatility(cov, s.w);
    if (mu) s.exp_ret = numerics::dot(*mu, s.w);
}

void check_mu(const Vec& mu, const Mat& cov) {
    if (static_cast<int>(mu.size()) != cov.rows) throw std::invalid_argument("portfolio: mu has the wrong size");
}

// Largest mu'w over the constraint set (an LP), or the documented fallback when it is unbounded.
double top_return(const Vec& mu, const Constraints& c, double r_min) {
    const int n = static_cast<int>(mu.size());
    const double scale = std::max(numerics::norm_inf(mu), 1e-300);
    Vec q = mu;
    for (double& v : q) v = -v / scale;
    const detail::QpSolve r = detail::solve_qp(build_qp(Mat(n, n), q, c));
    if (r.status == QpStatus::Solved || r.status == QpStatus::SolvedInaccurate) {
        double top = 0.0;
        for (int i = 0; i < n; ++i) top += mu[static_cast<std::size_t>(i)] * r.x[static_cast<std::size_t>(i)];
        return std::max(top, r_min);
    }
    if (r.status != QpStatus::DualInfeasible) return r_min;  // the LP could not be solved: a flat frontier
    const double hi = *std::max_element(mu.begin(), mu.end()), lo = *std::min_element(mu.begin(), mu.end());
    const double budget = c.budget ? c.budget_value : 1.0;
    return std::max(budget * hi, r_min + std::fabs(budget) * (hi - lo));
}

}  // namespace

Solution min_variance(const Mat& cov, const Constraints& c) {
    detail::check_cov(cov, "min_variance");
    Solution s = detail::solve_weights(cov, Vec(static_cast<std::size_t>(cov.rows), 0.0), c);
    fill_stats(s, cov, nullptr);
    return s;
}

Vec min_variance_closed_form(const Mat& cov) {
    detail::check_cov(cov, "min_variance_closed_form");
    const auto l = numerics::cholesky(cov);
    if (!l) throw std::invalid_argument("min_variance_closed_form: covariance is not SPD");
    Vec w = numerics::cholesky_solve(*l, Vec(static_cast<std::size_t>(cov.rows), 1.0));
    double sum = 0.0;
    for (const double v : w) sum += v;
    for (double& v : w) v /= sum;
    return w;
}

Solution mean_variance(const Vec& mu, const Mat& cov, double risk_aversion, const Constraints& c) {
    detail::check_cov(cov, "mean_variance");
    check_mu(mu, cov);
    if (!(risk_aversion > 0)) throw std::invalid_argument("mean_variance: risk_aversion must be positive");
    Mat P = cov;
    for (double& v : P.a) v *= risk_aversion;
    Vec q = mu;
    for (double& v : q) v = -v;
    Solution s = detail::solve_weights(P, q, c);
    fill_stats(s, cov, &mu);
    return s;
}

std::vector<Solution> efficient_frontier(const Vec& mu, const Mat& cov, const Constraints& c, int points) {
    detail::check_cov(cov, "efficient_frontier");
    check_mu(mu, cov);
    if (points < 1) throw std::invalid_argument("efficient_frontier: points must be >= 1");
    std::vector<Solution> out;
    out.push_back(min_variance(cov, c));
    fill_stats(out.front(), cov, &mu);
    if (points == 1 || out.front().w.empty()) return out;
    const int n = cov.rows;
    const double r_min = out.front().exp_ret;
    const double r_top = top_return(mu, c, r_min);
    // Stay a hair inside the feasible range so that rounding cannot make the last point infeasible.
    const double span = (r_top - r_min) * (1.0 - 1e-9);
    // The return row is scaled to unit size.
    const double scale = std::max(numerics::norm_inf(mu), 1e-300);
    const int base = c.A_ineq.rows;
    Constraints ck = c;
    ck.A_ineq = Mat(base + 1, n);
    for (int i = 0; i < base; ++i) {
        for (int j = 0; j < n; ++j) ck.A_ineq(i, j) = c.A_ineq(i, j);
    }
    for (int j = 0; j < n; ++j) ck.A_ineq(base, j) = -mu[static_cast<std::size_t>(j)] / scale;
    ck.b_ineq.push_back(0.0);
    for (int k = 1; k < points; ++k) {
        const double target = r_min + span * k / (points - 1);
        ck.b_ineq.back() = -target / scale;
        Solution s = detail::solve_weights(cov, Vec(static_cast<std::size_t>(n), 0.0), ck);
        fill_stats(s, cov, &mu);
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace meridian::portfolio
