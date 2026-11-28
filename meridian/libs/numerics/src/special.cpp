#include "meridian/numerics/special.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace meridian::numerics {

namespace {
constexpr double kPi = std::numbers::pi;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kTiny = 1e-300;
__extension__ typedef unsigned __int128 u128;  // exact binomials up to n = 120

// Gamma(x) for x >= 0.5 by the Lanczos approximation (g = 7, n = 9; ~1e-15 relative), exact factorials at integers.
double gamma_pos(double x) {
    if (x == std::floor(x) && x <= 171.0) {
        double f = 1.0;
        for (int i = 2; i < static_cast<int>(x); ++i) f *= i;
        return f;
    }
    static constexpr double c[9] = {0.99999999999980993,  676.5203681218851,   -1259.1392167224028,
                                    771.32342877765313,   -176.61502916214059, 12.507343278686905,
                                    -0.13857109526572012, 9.9843695780195716e-6, 1.5056327351493116e-7};
    const double xm = x - 1.0;
    double a = c[0];
    for (int i = 1; i < 9; ++i) a += c[i] / (xm + i);
    const double t = xm + 7.5;
    const double h = std::pow(t, 0.5 * xm + 0.25);  // split so that t^(x-1/2) does not overflow before exp(-t) acts
    return std::sqrt(2.0 * kPi) * h * std::exp(-t) * h * a;
}

double lgamma_stirling(double x) {  // x >= 15
    const double ix = 1.0 / x, ix2 = ix * ix;
    const double series = ix * (1.0 / 12 - ix2 * (1.0 / 360 - ix2 * (1.0 / 1260 - ix2 * (1.0 / 1680 - ix2 * (1.0 / 1188 - ix2 * (691.0 / 360360 - ix2 / 156))))));
    return (x - 0.5) * std::log(x) - x + 0.5 * std::log(2.0 * kPi) + series;
}

constexpr double kBetaEps = 1e-16;

double betacf(double a, double b, double x) {  // Lentz continued fraction (Numerical Recipes betacf)
    const double qab = a + b, qap = a + 1.0, qam = a - 1.0;
    double c = 1.0, d = 1.0 - qab * x / qap;
    if (std::fabs(d) < kTiny) d = kTiny;
    d = 1.0 / d;
    double h = d;
    for (int m = 1; m <= 20000; ++m) {
        const int m2 = 2 * m;
        double aa = m * (b - m) * x / ((qam + m2) * (a + m2));
        d = 1.0 + aa * d;
        if (std::fabs(d) < kTiny) d = kTiny;
        c = 1.0 + aa / c;
        if (std::fabs(c) < kTiny) c = kTiny;
        d = 1.0 / d;
        h *= d * c;
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2));
        d = 1.0 + aa * d;
        if (std::fabs(d) < kTiny) d = kTiny;
        c = 1.0 + aa / c;
        if (std::fabs(c) < kTiny) c = kTiny;
        d = 1.0 / d;
        const double del = d * c;
        h *= del;
        if (std::fabs(del - 1.0) < kBetaEps) break;
    }
    return h;
}

// Student t upper tail P(T > t) for t >= 0.
double t_tail(double t, double nu) { return 0.5 * beta_inc(0.5 * nu, 0.5, nu / (nu + t * t)); }

// Safeguarded Newton for a strictly increasing F on [0, inf): finds the root of F(x) = 0 given its derivative.
template <class F, class D>
double newton_bracketed(F f, D df, double x, double hi_start) {
    double lo = 0.0, hi = kInf;
    double fx = f(x);
    double step_hi = hi_start;
    for (int it = 0; it < 200; ++it) {
        if (fx == 0.0) return x;
        if (fx < 0) lo = std::max(lo, x);
        else hi = std::min(hi, x);
        double xn;
        const double d = df(x);
        xn = d > 0 && std::isfinite(d) ? x - fx / d : -1.0;
        if (!(xn > lo && xn < hi)) {
            if (hi == kInf) {
                step_hi *= 2.0;
                xn = std::max(2.0 * x, step_hi);
            } else xn = 0.5 * (lo + hi);
        }
        if (std::fabs(xn - x) <= 1e-16 * std::fabs(xn)) return xn;
        x = xn;
        fx = f(x);
        if (hi != kInf && hi - lo <= 4e-16 * hi) return x;
    }
    return x;
}
}  // namespace

double norm_inv(double p) {
    if (std::isnan(p) || p < 0.0 || p > 1.0) return kNaN;
    if (p == 0.0) return -kInf;
    if (p == 1.0) return kInf;
    const double q = p - 0.5;
    double val;
    if (std::fabs(q) <= 0.425) {
        const double r = 0.180625 - q * q;
        val = q * (((((((2.5090809287301226727e+3 * r + 3.3430575583588128105e+4) * r + 6.7265770927008700853e+4) * r +
                        4.5921953931549871457e+4) * r + 1.3731693765509461125e+4) * r + 1.9715909503065514427e+3) * r +
                      1.3314166789178437745e+2) * r + 3.3871328727963666080e+0) /
              (((((((5.2264952788528545610e+3 * r + 2.8729085735721942674e+4) * r + 3.9307895800092710610e+4) * r +
                   2.1213794301586595867e+4) * r + 5.3941960214247511077e+3) * r + 6.8718700749205790830e+2) * r +
                 4.2313330701600911252e+1) * r + 1.0);
        return val;
    }
    double r = std::sqrt(-std::log(q < 0 ? p : 1.0 - p));
    if (r <= 5.0) {
        r -= 1.6;
        val = (((((((7.74545014278341407640e-4 * r + 2.27238449892691845833e-2) * r + 2.41780725177450611770e-1) * r +
                    1.27045825245236838258e+0) * r + 3.64784832476320460504e+0) * r + 5.76949722146069140550e+0) * r +
                  4.63033784615654529590e+0) * r + 1.42343711074968357734e+0) /
              (((((((1.05075007164441684324e-9 * r + 5.47593808499534494600e-4) * r + 1.51986665636164571966e-2) * r +
                   1.48103976427480074590e-1) * r + 6.89767334985100004550e-1) * r + 1.67638483018380384940e+0) * r +
                 2.05319162663775882187e+0) * r + 1.0);
    } else {
        r -= 5.0;
        val = (((((((2.01033439929228813265e-7 * r + 2.71155556874348757815e-5) * r + 1.24266094738807843860e-3) * r +
                    2.65321895265761230930e-2) * r + 2.96560571828504891230e-1) * r + 1.78482653991729133580e+0) * r +
                  5.46378491116411436990e+0) * r + 6.65790464350110377720e+0) /
              (((((((2.04426310338993978564e-15 * r + 1.42151175831644588870e-7) * r + 1.84631831751005468180e-5) * r +
                   7.86869131145613259100e-4) * r + 1.48753612908506148525e-2) * r + 1.36929880922735805310e-1) * r +
                 5.99832206555887937690e-1) * r + 1.0);
    }
    return q < 0 ? -val : val;
}

double erfi_series(double x) {
    const double ax = std::fabs(x), x2 = x * x;  // odd function: sum with |x|, restore the sign at the end
    double t = ax, sum = ax;
    for (int n = 1; n < 2000; ++n) {
        t *= x2 / n;
        const double term = t / (2 * n + 1);
        sum += term;
        if (term < 1e-17 * sum && n > x2) break;
    }
    return (x < 0 ? -2.0 : 2.0) / std::sqrt(kPi) * sum;
}

double erfi_asymptotic(double x) {
    const double ax = std::fabs(x), y = 1.0 / (2.0 * ax * ax);
    double term = 1.0, sum = 1.0;
    for (int k = 1; k < 200; ++k) {
        const double next = term * (2 * k - 1) * y;
        if (next >= term || next < 1e-17) break;
        term = next;
        sum += term;
    }
    const double v = 2.0 / std::sqrt(kPi) * std::exp(ax * ax) * sum / (2.0 * ax);  // (2/sqrt pi) e^{x^2} D(x)
    return x < 0 ? -v : v;
}

double erfi(double x) {
    if (std::isnan(x)) return x;
    return std::fabs(x) <= kErfiSwitch ? erfi_series(x) : erfi_asymptotic(x);
}

double tgamma_(double x) {
    if (std::isnan(x) || x == -kInf) return kNaN;
    if (x == kInf) return kInf;
    if (x >= 0.5) return x > 171.7 ? kInf : gamma_pos(x);
    if (x == std::floor(x)) return kNaN;  // 0, -1, -2, ... are poles
    if (x > 0) return gamma_pos(x + 1.0) / x;
    return kPi / (std::sin(kPi * x) * tgamma_(1.0 - x));
}

double lgamma_(double x) {
    if (std::isnan(x)) return x;
    if (x == kInf) return kInf;
    if (x <= 0.0) {
        if (x == std::floor(x)) return kInf;
        return std::log(kPi / std::fabs(std::sin(kPi * x))) - lgamma_(1.0 - x);
    }
    if (x == 1.0 || x == 2.0) return 0.0;
    if (x >= 15.0) return lgamma_stirling(x);
    if (x < 0.5) return lgamma_(x + 1.0) - std::log(x);
    return std::log(gamma_pos(x));
}

double rgamma_(double x) {
    if (std::isnan(x)) return x;
    if (x <= 0.0 && x == std::floor(x)) return 0.0;
    if (x > 171.0) return std::exp(-lgamma_(x));
    if (x >= 0.5) return 1.0 / gamma_pos(x);
    return std::sin(kPi * x) * tgamma_(1.0 - x) / kPi;  // reflection; accurate for x < 0.5 where Gamma(1 - x) is moderate
}

double gamma_p(double a, double x) {
    if (!(a > 0) || std::isnan(x)) return kNaN;
    if (x <= 0) return 0.0;
    if (x == kInf) return 1.0;
    if (x >= a + 1.0) return 1.0 - gamma_q(a, x);
    double ap = a, term = 1.0 / a, sum = term;
    for (int n = 0; n < 100000; ++n) {
        ap += 1.0;
        term *= x / ap;
        sum += term;
        if (std::fabs(term) < std::fabs(sum) * 1e-17) break;
    }
    return sum * std::exp(-x + a * std::log(x) - lgamma_(a));
}

double gamma_q(double a, double x) {
    if (!(a > 0) || std::isnan(x)) return kNaN;
    if (x <= 0) return 1.0;
    if (x == kInf) return 0.0;
    if (x < a + 1.0) return 1.0 - gamma_p(a, x);
    double b = x + 1.0 - a, c = 1.0 / kTiny, d = 1.0 / b, h = d;
    for (int i = 1; i < 100000; ++i) {
        const double an = -i * (i - a);
        b += 2.0;
        d = an * d + b;
        if (std::fabs(d) < kTiny) d = kTiny;
        c = b + an / c;
        if (std::fabs(c) < kTiny) c = kTiny;
        d = 1.0 / d;
        const double del = d * c;
        h *= del;
        if (std::fabs(del - 1.0) < 1e-16) break;
    }
    return std::exp(-x + a * std::log(x) - lgamma_(a)) * h;
}

double chi2_cdf(double x, double k) { return gamma_p(0.5 * k, 0.5 * x); }

double chi2_inv(double p, double k) {
    if (!(p >= 0.0 && p <= 1.0) || !(k > 0)) return kNaN;
    if (p == 0.0) return 0.0;
    if (p == 1.0) return kInf;
    const double a = 0.5 * k, lg = lgamma_(a), q = 1.0 - p;
    const auto f = [&](double y) { return p < 0.5 ? gamma_p(a, y) - p : q - gamma_q(a, y); };
    const auto df = [&](double y) { return std::exp(-y + (a - 1.0) * std::log(y) - lg); };
    const double wh = 1.0 - 1.0 / (9.0 * a) + norm_inv(p) / (3.0 * std::sqrt(a));  // Wilson-Hilferty start
    const double y0 = std::max(a * wh * wh * wh, 1e-8);
    return 2.0 * newton_bracketed(f, df, y0, std::max(2.0 * a, 1.0));
}

double beta_inc(double a, double b, double x) {
    if (!(a > 0) || !(b > 0) || std::isnan(x)) return kNaN;
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    const double bt = std::exp(lgamma_(a + b) - lgamma_(a) - lgamma_(b) + a * std::log(x) + b * std::log1p(-x));
    if (x < (a + 1.0) / (a + b + 2.0)) return bt * betacf(a, b, x) / a;
    return 1.0 - bt * betacf(b, a, 1.0 - x) / b;
}

double student_t_cdf(double x, double nu) {
    if (!(nu > 0) || std::isnan(x)) return kNaN;
    if (x == 0.0) return 0.5;
    const double tail = t_tail(std::fabs(x), nu);
    return x > 0 ? 1.0 - tail : tail;
}

double student_t_inv(double p, double nu) {
    if (!(p >= 0.0 && p <= 1.0) || !(nu > 0)) return kNaN;
    if (p == 0.5) return 0.0;
    if (p == 0.0) return -kInf;
    if (p == 1.0) return kInf;
    const double q = p < 0.5 ? p : 1.0 - p;  // upper-tail probability of the positive solution
    const double lc = lgamma_(0.5 * (nu + 1.0)) - lgamma_(0.5 * nu) - 0.5 * std::log(nu * kPi);
    const auto f = [&](double t) { return q - t_tail(t, nu); };  // increasing in t
    const auto df = [&](double t) { return std::exp(lc - 0.5 * (nu + 1.0) * std::log1p(t * t / nu)); };
    const double t = newton_bracketed(f, df, std::max(std::fabs(norm_inv(q)), 0.1), 2.0);
    return p < 0.5 ? -t : t;
}

double binomial(int n, int k) {
    if (n < 0 || k < 0 || k > n) return 0.0;
    k = std::min(k, n - k);
    if (n <= 120) {
        u128 c = 1;
        for (int i = 1; i <= k; ++i) c = c * static_cast<unsigned>(n - k + i) / static_cast<unsigned>(i);
        return static_cast<double>(c);
    }
    return std::round(std::exp(lgamma_(n + 1.0) - lgamma_(k + 1.0) - lgamma_(n - k + 1.0)));
}

}  // namespace meridian::numerics
