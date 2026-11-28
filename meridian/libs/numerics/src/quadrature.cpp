#include "meridian/numerics/quadrature.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace meridian::numerics {

namespace {

// QUADPACK QK15 nodes and weights (positive half; index 7 is the centre). Gauss G7 weights for nodes 1, 3, 5, 7.
constexpr double kXgk[8] = {0.991455371120812639206854697526329, 0.949107912342758524526189684047851,
                            0.864864423359769072789712788640926, 0.741531185599394439863864773280788,
                            0.586087235467691130294144838258730, 0.405845151377397166906606412076961,
                            0.207784955007898467600689403773245, 0.0};
constexpr double kWgk[8] = {0.022935322010529224963732008058970, 0.063092092629978553290700663189204,
                            0.104790010322250183839876322541518, 0.140653259715525918745189590510238,
                            0.169004726639267902826583426598550, 0.190350578064785409913256402421014,
                            0.204432940075298892414161999234649, 0.209482141084727828012999174891714};
constexpr double kWg[4] = {0.129484966168869693270611432679082, 0.279705391489276667901467771423780,
                           0.381830050505118944950369775488975, 0.417959183673469387755102040816327};

struct Kronrod {
    double k, err, abs_int;
};

Kronrod g7k15(const std::function<double(double)>& f, double a, double b) {
    const double c = 0.5 * (a + b), h = 0.5 * (b - a);
    const double fc = f(c);
    double resk = kWgk[7] * fc, resg = kWg[3] * fc, resabs = kWgk[7] * std::fabs(fc);
    for (int j = 0; j < 7; ++j) {
        const double dx = h * kXgk[j];
        const double f1 = f(c - dx), f2 = f(c + dx);
        resk += kWgk[j] * (f1 + f2);
        resabs += kWgk[j] * (std::fabs(f1) + std::fabs(f2));
        if (j % 2 == 1) resg += kWg[j / 2] * (f1 + f2);
    }
    return {resk * h, std::fabs((resk - resg) * h), resabs * std::fabs(h)};
}

double adaptive(const std::function<double(double)>& f, double a, double b, double tol, int depth, int max_depth) {
    const Kronrod r = g7k15(f, a, b);
    const double floor_err = 50.0 * std::numeric_limits<double>::epsilon() * r.abs_int;
    if (!std::isfinite(r.k) || r.err <= std::max(tol, floor_err) || depth >= max_depth) return r.k;
    const double m = 0.5 * (a + b);
    return adaptive(f, a, m, 0.5 * tol, depth + 1, max_depth) + adaptive(f, m, b, 0.5 * tol, depth + 1, max_depth);
}

}  // namespace

GaussRule gauss_legendre(int n) {
    if (n < 1) throw std::invalid_argument("gauss_legendre: n must be >= 1");
    GaussRule r;
    r.x.assign(static_cast<std::size_t>(n), 0.0);
    r.w.assign(static_cast<std::size_t>(n), 0.0);
    const long double pi = 3.141592653589793238462643383279502884L;
    const int half = (n + 1) / 2;
    for (int i = 0; i < half; ++i) {
        const bool centre = (n % 2 == 1) && i == half - 1;
        long double z = centre ? 0.0L : std::cos(pi * (static_cast<long double>(i) + 0.75L) / (static_cast<long double>(n) + 0.5L));
        long double pp = 1.0L;
        for (int it = 0; it < 100; ++it) {
            long double p1 = 1.0L, p2 = 0.0L;
            for (int j = 1; j <= n; ++j) {
                const long double p3 = p2;
                p2 = p1;
                p1 = ((2.0L * j - 1.0L) * z * p2 - (j - 1.0L) * p3) / j;
            }
            pp = n * (z * p1 - p2) / (z * z - 1.0L);
            if (centre) break;
            const long double dz = p1 / pp;
            z -= dz;
            if (std::fabs(dz) < 1e-19L) {
                // one more evaluation of pp at the converged node
                long double q1 = 1.0L, q2 = 0.0L;
                for (int j = 1; j <= n; ++j) {
                    const long double q3 = q2;
                    q2 = q1;
                    q1 = ((2.0L * j - 1.0L) * z * q2 - (j - 1.0L) * q3) / j;
                }
                pp = n * (z * q1 - q2) / (z * z - 1.0L);
                break;
            }
        }
        const double xd = static_cast<double>(z);
        const double wd = static_cast<double>(2.0L / ((1.0L - z * z) * pp * pp));
        const std::size_t lo = static_cast<std::size_t>(i), hi = static_cast<std::size_t>(n - 1 - i);
        r.x[lo] = -xd;  // nodes ascending: i = 0 is the most negative
        r.x[hi] = xd;
        r.w[lo] = r.w[hi] = wd;
    }
    if (n % 2 == 1) r.x[static_cast<std::size_t>(n / 2)] = 0.0;
    return r;
}

double integrate_gl(const std::function<double(double)>& f, double a, double b, int n) {
    const GaussRule r = gauss_legendre(n);
    const double c = 0.5 * (a + b), h = 0.5 * (b - a);
    double s = 0;
    for (std::size_t i = 0; i < r.x.size(); ++i) s += r.w[i] * f(c + h * r.x[i]);
    return s * h;
}

double integrate_adaptive(const std::function<double(double)>& f, double a, double b, double tol, int max_depth) {
    if (a == b) return 0.0;
    if (a > b) return -integrate_adaptive(f, b, a, tol, max_depth);
    return adaptive(f, a, b, tol, 0, max_depth);
}

double integrate_semi_infinite(const std::function<double(double)>& f, double a, double tol) {
    const auto g = [&](double t) {
        const double u = 1.0 - t;
        const double fx = f(a + t / u);
        return fx == 0.0 ? 0.0 : fx / (u * u);
    };
    return integrate_adaptive(g, 0.0, 1.0, tol);
}

}  // namespace meridian::numerics
