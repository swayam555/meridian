#include "meridian/risk/evt.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <vector>

#include "meridian/numerics/optim.hpp"
#include "meridian/numerics/quantile.hpp"

namespace meridian::risk {
namespace {
struct Excess {
    std::vector<double> y;  // sorted ascending, all > 0
    double u;
    std::int64_t n;
};

Excess excesses(std::span<const double> losses, double q) {
    if (!(q > 0.0 && q < 1.0)) throw std::invalid_argument("pot: threshold_quantile must be in (0, 1)");
    if (losses.empty()) throw std::invalid_argument("pot: empty sample");
    Excess e;
    e.n = static_cast<std::int64_t>(losses.size());
    e.u = numerics::quantile_type7(std::vector<double>(losses.begin(), losses.end()), q);
    for (const double x : losses) {
        if (x > e.u) e.y.push_back(x - e.u);
    }
    if (e.y.size() < 20) throw std::invalid_argument("pot: fewer than 20 exceedances");
    std::sort(e.y.begin(), e.y.end());
    return e;
}

GpdFit pwm_of(const Excess& e) {
    const std::size_t m = e.y.size();
    double a0 = 0.0, a1 = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        a0 += e.y[i];
        a1 += e.y[i] * static_cast<double>(m - 1 - i) / static_cast<double>(m - 1);  // (n-i)/(n-1), i from 1
    }
    a0 /= static_cast<double>(m);
    a1 /= static_cast<double>(m);
    const double d = a0 - 2.0 * a1;
    return {2.0 - a0 / d, 2.0 * a0 * a1 / d, e.u, static_cast<std::int64_t>(m), e.n};
}

// Profile log-likelihood of the GPD in t = theta * ymean, theta = xi/beta; xi(theta) = mean ln(1 + theta y).
// Returns -inf outside the support. l = -m ln(xi/theta) - m (xi + 1); the theta -> 0 limit is the exponential model.
struct Profile {
    const std::vector<double>& y;
    double ymean, ymax;
    double operator()(double t) const {
        const double m = static_cast<double>(y.size());
        const double theta = t / ymean;
        if (!(1.0 + theta * ymax > 0.0)) return -std::numeric_limits<double>::infinity();
        if (std::fabs(t) < 1e-9) return -m * std::log(ymean) - m;
        double xi = 0.0;
        for (const double v : y) xi += std::log1p(theta * v);
        xi /= m;
        if (std::fabs(xi) < 1e-300) return -m * std::log(ymean) - m;
        return -m * std::log(xi / theta) - m * (xi + 1.0);
    }
};
}  // namespace

GpdFit pot_pwm(std::span<const double> losses, double q) { return pwm_of(excesses(losses, q)); }

GpdFit pot_fit(std::span<const double> losses, double q) {
    const Excess e = excesses(losses, q);
    const double m = static_cast<double>(e.y.size());
    double ymean = 0.0;
    for (const double v : e.y) ymean += v;
    ymean /= m;
    const double ymax = e.y.back();
    const Profile prof{e.y, ymean, ymax};
    const double t_lo = -ymean / ymax * (1.0 - 1e-6);  // support edge 1 + theta ymax > 0
    constexpr double t_hi = 60.0;
    // Grid: the negative half linearly, the positive half geometrically from 1e-3 plus 0 and the PWM start.
    std::vector<double> grid;
    for (int i = 0; i <= 60; ++i) grid.push_back(t_lo * (1.0 - static_cast<double>(i) / 60.0));
    grid.push_back(0.0);
    for (int i = 0; i <= 90; ++i) grid.push_back(1e-3 * std::pow(t_hi / 1e-3, static_cast<double>(i) / 90.0));
    const GpdFit pw = pwm_of(e);
    if (pw.beta > 0.0 && std::isfinite(pw.xi) && std::isfinite(pw.beta)) {
        const double t0 = pw.xi / pw.beta * ymean;
        if (t0 > t_lo && t0 < t_hi) grid.push_back(t0);
    }
    std::sort(grid.begin(), grid.end());
    std::vector<double> val(grid.size());
    std::size_t bi = 0;
    for (std::size_t i = 0; i < grid.size(); ++i) {
        val[i] = prof(grid[i]);
        if (val[i] > val[bi]) bi = i;
    }
    const double a = grid[bi == 0 ? 0 : bi - 1], b = grid[bi + 1 < grid.size() ? bi + 1 : bi];
    double t = grid[bi];
    if (b > a) {
        const auto r = numerics::brent_min([&](double x) { return -prof(x); }, a, b, 1e-12, 200);
        if (prof(r.x) >= val[bi]) t = r.x;
    }
    const double theta = t / ymean;
    double xi = 0.0;
    if (std::fabs(t) < 1e-9) {
        return {0.0, ymean, e.u, static_cast<std::int64_t>(e.y.size()), e.n};
    }
    for (const double v : e.y) xi += std::log1p(theta * v);
    xi /= m;
    return {xi, xi / theta, e.u, static_cast<std::int64_t>(e.y.size()), e.n};
}

VarEs pot_var_es(const GpdFit& f, double c) {
    if (!(c > 0.0 && c < 1.0)) throw std::invalid_argument("pot_var_es: c must be in (0, 1)");
    const double tail = static_cast<double>(f.n) / static_cast<double>(f.n_exceed) * (1.0 - c);
    if (!(tail < 1.0)) throw std::invalid_argument("pot_var_es: c is below the threshold quantile");
    double var;
    if (std::fabs(f.xi) < 1e-10) var = f.threshold - f.beta * std::log(tail);
    else var = f.threshold + f.beta / f.xi * (std::pow(tail, -f.xi) - 1.0);
    const double es = f.xi >= 1.0 ? std::numeric_limits<double>::infinity()
                                  : var / (1.0 - f.xi) + (f.beta - f.xi * f.threshold) / (1.0 - f.xi);
    return {var, es};
}

double hill_estimator(std::span<const double> losses, int k) {
    if (k < 1 || static_cast<std::size_t>(k) >= losses.size()) throw std::invalid_argument("hill_estimator: need 1 <= k < n");
    std::vector<double> x(losses.begin(), losses.end());
    std::nth_element(x.begin(), x.begin() + k, x.end(), std::greater<>());
    const double xk1 = x[static_cast<std::size_t>(k)];
    if (!(xk1 > 0.0)) throw std::invalid_argument("hill_estimator: the top k+1 observations must be positive");
    double s = 0.0;
    for (int i = 0; i < k; ++i) s += std::log(x[static_cast<std::size_t>(i)]);  // x[0..k-1] are the k largest
    return s / k - std::log(xk1);
}

}  // namespace meridian::risk
