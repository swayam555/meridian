// Brent root finder and minimiser (Brent 1973), Nelder-Mead simplex.
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include "meridian/numerics/optim.hpp"

namespace meridian::numerics {

namespace {
constexpr double kEps = std::numeric_limits<double>::epsilon();
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }
}  // namespace

RootResult brent_root(const std::function<double(double)>& f, double a, double b, double xtol, int max_iter) {
    double fa = f(a), fb = f(b);
    if (fa == 0.0) return {a, 0, true};
    if (fb == 0.0) return {b, 0, true};
    if ((fa > 0) == (fb > 0)) return {std::fabs(fa) < std::fabs(fb) ? a : b, 0, false};
    double c = b, fc = fb, d = b - a, e = d;
    for (int iter = 1; iter <= max_iter; ++iter) {
        if ((fb > 0 && fc > 0) || (fb < 0 && fc < 0)) {
            c = a;
            fc = fa;
            d = b - a;
            e = d;
        }
        if (std::fabs(fc) < std::fabs(fb)) {
            a = b;
            b = c;
            c = a;
            fa = fb;
            fb = fc;
            fc = fa;
        }
        const double tol1 = 2.0 * kEps * std::fabs(b) + 0.5 * xtol, xm = 0.5 * (c - b);
        if (std::fabs(xm) <= tol1 || fb == 0.0) return {b, iter, true};
        if (std::fabs(e) >= tol1 && std::fabs(fa) > std::fabs(fb)) {
            double p, q;
            const double s = fb / fa;
            if (a == c) {
                p = 2.0 * xm * s;
                q = 1.0 - s;
            } else {
                const double qq = fa / fc, r = fb / fc;
                p = s * (2.0 * xm * qq * (qq - r) - (b - a) * (r - 1.0));
                q = (qq - 1.0) * (r - 1.0) * (s - 1.0);
            }
            if (p > 0) q = -q;
            p = std::fabs(p);
            const double min1 = 3.0 * xm * q - std::fabs(tol1 * q), min2 = std::fabs(e * q);
            if (2.0 * p < std::min(min1, min2)) {
                e = d;
                d = p / q;
            } else {
                d = xm;
                e = d;
            }
        } else {
            d = xm;
            e = d;
        }
        a = b;
        fa = fb;
        b += std::fabs(d) > tol1 ? d : std::copysign(tol1, xm);
        fb = f(b);
    }
    return {b, max_iter, false};
}

RootResult brent_min(const std::function<double(double)>& f, double a, double b, double xtol, int max_iter) {
    constexpr double kGold = 0.3819660112501051;
    const double sq = std::sqrt(kEps);
    if (a > b) std::swap(a, b);
    double x = a + kGold * (b - a), w = x, v = x, e = 0.0, d = 0.0;
    double fx = f(x), fw = fx, fv = fx;
    for (int iter = 1; iter <= max_iter; ++iter) {
        const double xm = 0.5 * (a + b), tol1 = sq * std::fabs(x) + xtol / 3.0, tol2 = 2.0 * tol1;
        if (std::fabs(x - xm) <= tol2 - 0.5 * (b - a)) return {x, iter, true};
        bool golden = true;
        if (std::fabs(e) > tol1) {
            double r = (x - w) * (fx - fv), q = (x - v) * (fx - fw), p = (x - v) * q - (x - w) * r;
            q = 2.0 * (q - r);
            if (q > 0) p = -p;
            q = std::fabs(q);
            const double etemp = e;
            e = d;
            if (!(std::fabs(p) >= std::fabs(0.5 * q * etemp) || p <= q * (a - x) || p >= q * (b - x))) {
                d = p / q;
                const double u = x + d;
                if (u - a < tol2 || b - u < tol2) d = std::copysign(tol1, xm - x);
                golden = false;
            }
        }
        if (golden) {
            e = x >= xm ? a - x : b - x;
            d = kGold * e;
        }
        const double u = std::fabs(d) >= tol1 ? x + d : x + std::copysign(tol1, d);
        const double fu = f(u);
        if (fu < fx) {  // strict: a tie must not drag x away from a point that parabolic steps already hit exactly
            if (u >= x) a = x;
            else b = x;
            v = w;
            w = x;
            x = u;
            fv = fw;
            fw = fx;
            fx = fu;
        } else {
            if (u < x) a = u;
            else b = u;
            if (fu <= fw || w == x) {
                v = w;
                w = u;
                fv = fw;
                fw = fu;
            } else if (fu <= fv || v == x || v == w) {
                v = u;
                fv = fu;
            }
        }
    }
    return {x, max_iter, false};
}

NmResult nelder_mead(const std::function<double(std::span<const double>)>& f, Vec x0, double step, double ftol,
                     int max_iter) {
    const int n = static_cast<int>(x0.size());
    std::vector<Vec> s(ix(n + 1), x0);
    for (int i = 0; i < n; ++i) s[ix(i + 1)][ix(i)] += step;
    Vec fv(ix(n + 1));
    for (int i = 0; i <= n; ++i) fv[ix(i)] = f(std::span<const double>(s[ix(i)]));
    std::vector<int> o(ix(n + 1));
    const double size_tol = std::sqrt(ftol);
    NmResult out{x0, 0.0, 0, false};
    const auto point = [&](const Vec& c, const Vec& to, double t) {  // c + t (to - c)
        Vec p(ix(n));
        for (int j = 0; j < n; ++j) p[ix(j)] = c[ix(j)] + t * (to[ix(j)] - c[ix(j)]);
        return p;
    };
    int iter = 0;
    for (; iter < max_iter; ++iter) {
        std::iota(o.begin(), o.end(), 0);
        std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return fv[ix(a)] < fv[ix(b)]; });
        const int best = o.front(), worst = o.back(), second = o[ix(n - 1)];
        double size = 0;
        for (int i = 0; i <= n; ++i) {
            for (int j = 0; j < n; ++j) size = std::max(size, std::fabs(s[ix(i)][ix(j)] - s[ix(best)][ix(j)]));
        }
        if (fv[ix(worst)] - fv[ix(best)] <= ftol && size <= size_tol) {
            out.converged = true;
            break;
        }
        Vec c(ix(n), 0.0);
        for (int i = 0; i <= n; ++i) {
            if (i == worst) continue;
            for (int j = 0; j < n; ++j) c[ix(j)] += s[ix(i)][ix(j)] / n;
        }
        const Vec xr = point(c, s[ix(worst)], -1.0);
        const double fr = f(std::span<const double>(xr));
        bool shrink = false;
        if (fr < fv[ix(best)]) {
            const Vec xe = point(c, s[ix(worst)], -2.0);
            const double fe = f(std::span<const double>(xe));
            if (fe < fr) {
                s[ix(worst)] = xe;
                fv[ix(worst)] = fe;
            } else {
                s[ix(worst)] = xr;
                fv[ix(worst)] = fr;
            }
        } else if (fr < fv[ix(second)]) {
            s[ix(worst)] = xr;
            fv[ix(worst)] = fr;
        } else if (fr < fv[ix(worst)]) {
            const Vec xc = point(c, xr, 0.5);
            const double fc = f(std::span<const double>(xc));
            if (fc <= fr) {
                s[ix(worst)] = xc;
                fv[ix(worst)] = fc;
            } else shrink = true;
        } else {
            const Vec xc = point(c, s[ix(worst)], 0.5);
            const double fc = f(std::span<const double>(xc));
            if (fc < fv[ix(worst)]) {
                s[ix(worst)] = xc;
                fv[ix(worst)] = fc;
            } else shrink = true;
        }
        if (shrink) {
            for (int i = 0; i <= n; ++i) {
                if (i == best) continue;
                s[ix(i)] = point(s[ix(best)], s[ix(i)], 0.5);
                fv[ix(i)] = f(std::span<const double>(s[ix(i)]));
            }
        }
    }
    int bi = 0;
    for (int i = 1; i <= n; ++i) {
        if (fv[ix(i)] < fv[ix(bi)]) bi = i;
    }
    out.x = s[ix(bi)];
    out.f = fv[ix(bi)];
    out.iters = iter;
    return out;
}

}  // namespace meridian::numerics
