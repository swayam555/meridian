#include "meridian/alpha/adf.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include <qc/stats.hpp>

#include "ls.hpp"
#include "tables.hpp"

namespace meridian::alpha {
namespace {
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }
int trend_index(Trend t) { return t == Trend::None ? 0 : t == Trend::Const ? 1 : 2; }
int n_det(Trend t) { return t == Trend::None ? 0 : t == Trend::Const ? 1 : 2; }
int level_index(double level) {
    if (std::fabs(level - 0.01) < 1e-12) return 0;
    if (std::fabs(level - 0.05) < 1e-12) return 1;
    if (std::fabs(level - 0.10) < 1e-12) return 2;
    throw std::invalid_argument("adf_critical: level must be 0.01, 0.05 or 0.10");
}

struct Reg {
    double stat = 0.0;
    int nobs = 0;
    bool ok = false;
};

// Rows t = first .. n-1 of  dy_t ~ y_{t-1}, [1], [trend], dy_{t-1..t-p}; requires first >= p + 1. The lags come last so
// that the regressions for smaller p are the leading columns of this design.
std::pair<numerics::Mat, std::vector<double>> design(std::span<const double> y, Trend trend, int p, int first) {
    const int m = static_cast<int>(y.size()) - first;
    numerics::Mat X(m, 1 + n_det(trend) + p);
    std::vector<double> dy(ix(m));
    for (int r = 0; r < m; ++r) {
        const int t = first + r;
        dy[ix(r)] = y[ix(t)] - y[ix(t - 1)];
        X(r, 0) = y[ix(t - 1)];
        int c = 1;
        if (trend != Trend::None) X(r, c++) = 1.0;
        if (trend == Trend::ConstTrend) X(r, c++) = static_cast<double>(r + 1);
        for (int i = 1; i <= p; ++i) X(r, c++) = y[ix(t - i)] - y[ix(t - i - 1)];
    }
    return {std::move(X), std::move(dy)};
}

Reg run_regression(std::span<const double> y, Trend trend, int p, int first) {
    Reg out;
    out.nobs = static_cast<int>(y.size()) - first;
    if (out.nobs <= 2 + p + n_det(trend)) return out;
    const auto [X, dy] = design(y, trend, p, first);
    const auto fit = detail::ls_fit(X, dy);
    if (!fit.ok || fit.dof <= 0) return out;
    out.stat = fit.beta[0] / std::sqrt(fit.rss / fit.dof * fit.xtx_inv(0, 0));
    out.ok = true;
    return out;
}

// The p in 0..pmax with the smallest AIC / BIC on the common rows t = pmax + 1 .. n-1 (ties go to the smaller p).
int select_lags(std::span<const double> y, Trend trend, int pmax, bool aic) {
    const int m = static_cast<int>(y.size()) - pmax - 1;
    const int base = 1 + n_det(trend);
    std::vector<double> rss;
    int top = pmax;
    for (; top >= 0 && rss.empty(); --top) {  // drop the longest lags if the full design is rank deficient
        if (m <= base + top + 1) continue;
        const auto [X, dy] = design(y, trend, top, pmax + 1);
        rss = detail::ls_nested_rss(X, dy);
    }
    ++top;
    int best = 0;
    double best_ic = std::numeric_limits<double>::infinity();
    for (int p = 0; p <= top && !rss.empty(); ++p) {
        const int k = base + p;
        const double r = rss[ix(k)];
        if (!(r > 0.0)) continue;
        const double pen = aic ? 2.0 : std::log(static_cast<double>(m));
        const double ic = static_cast<double>(m) * std::log(r / m) + pen * k;
        if (ic < best_ic) best_ic = ic, best = p;
    }
    return best;
}

AdfResult finish(const Reg& r, Trend trend, int lags) {
    AdfResult a;
    a.stat = r.stat, a.lags = lags, a.nobs = r.nobs;
    a.pvalue_approx = adf_pvalue(r.stat, trend, 1);
    a.crit1 = adf_critical(trend, 0.01, r.nobs, 1);
    a.crit5 = adf_critical(trend, 0.05, r.nobs, 1);
    a.crit10 = adf_critical(trend, 0.10, r.nobs, 1);
    return a;
}

void check_series(std::span<const double> y) {
    if (y.size() < 25) throw std::invalid_argument("adf: series too short");
    for (double v : y)
        if (!std::isfinite(v)) throw std::invalid_argument("adf: non-finite value");
}
}  // namespace

double adf_critical(Trend trend, double level, std::int64_t n, int n_vars) {
    const int li = level_index(level);
    if (n_vars < 1 || n_vars > detail::kTauMaxN) throw std::invalid_argument("adf_critical: n_vars must be in 1..6");
    const auto& c = detail::kTauCrit[trend_index(trend)][n_vars - 1][li];
    if (std::isnan(c[0])) throw std::invalid_argument("adf_critical: no MacKinnon (2010) surface for this case");
    if (n <= 0) return c[0];
    const double inv = 1.0 / static_cast<double>(n);
    return c[0] + inv * (c[1] + inv * (c[2] + inv * c[3]));
}

double adf_pvalue(double stat, Trend trend, int n_vars) {
    if (n_vars < 1 || n_vars > detail::kTauMaxN) throw std::invalid_argument("adf_pvalue: n_vars must be in 1..6");
    const int ti = trend_index(trend), N = n_vars - 1;
    if (!std::isfinite(stat)) return std::isnan(stat) ? stat : (stat < 0 ? 0.0 : 1.0);
    if (stat > detail::kTauMax[ti][N]) return 1.0;
    if (stat < detail::kTauMin[ti][N]) return 0.0;
    double v;
    if (stat <= detail::kTauStar[ti][N]) {
        const double* c = detail::kTauSmallP[ti][N];
        v = c[0] + stat * (c[1] + stat * c[2]);
    } else {
        const double* c = detail::kTauLargeP[ti][N];
        v = c[0] + stat * (c[1] + stat * (c[2] + stat * c[3]));
    }
    return qc::norm_cdf(v);
}

AdfResult adf_fixed(std::span<const double> y, Trend trend, int lags) {
    check_series(y);
    if (lags < 0) throw std::invalid_argument("adf_fixed: lags must be >= 0");
    const Reg r = run_regression(y, trend, lags, lags + 1);
    if (!r.ok) throw std::invalid_argument("adf_fixed: too few rows for this many lags or singular design");
    return finish(r, trend, lags);
}

AdfResult adf(std::span<const double> y, Trend trend, int max_lags, bool aic) {
    check_series(y);
    const int n = static_cast<int>(y.size());
    const int cap = (n - 1) / 2 - n_det(trend) - 1;
    int pmax = max_lags >= 0 ? max_lags
                             : static_cast<int>(std::floor(12.0 * std::pow(static_cast<double>(n) / 100.0, 0.25)));
    pmax = std::max(0, std::min(pmax, cap));
    const int best = select_lags(y, trend, pmax, aic);
    const Reg r = run_regression(y, trend, best, best + 1);
    if (!r.ok) throw std::invalid_argument("adf: singular design");
    return finish(r, trend, best);
}

}  // namespace meridian::alpha
