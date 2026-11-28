// Fractional Adams predictor-corrector (weights as verified in research/02 section 3.1). O(N^2) per solve.
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "meridian/numerics/special.hpp"
#include "meridian/pricing/rough_heston.hpp"
#include "rough_heston_detail.hpp"

namespace meridian::pricing {
namespace detail {

AdamsGrid::AdamsGrid(double alpha_, double T, int N_) : alpha(alpha_), dt(T / N_), N(N_) {
    if (!(alpha > 0.0 && alpha <= 1.0) || !(T > 0.0) || N < 1) {
        throw std::invalid_argument("fractional Adams: need alpha in (0, 1], T > 0, N >= 1");
    }
    const double da = std::pow(dt, alpha);
    cb = da * numerics::rgamma_(alpha + 1.0);
    ca = da * numerics::rgamma_(alpha + 2.0);
    const auto n = static_cast<std::size_t>(N);
    std::vector<double> pa(n + 2), pa1(n + 2);  // m^alpha, m^{alpha+1}
    for (std::size_t m = 0; m < n + 2; ++m) {
        pa[m] = std::pow(static_cast<double>(m), alpha);
        pa1[m] = pa[m] * static_cast<double>(m);
    }
    b.resize(n);
    w.resize(n);
    a0.resize(n);
    for (std::size_t m = 0; m < n; ++m) {
        b[m] = pa[m + 1] - pa[m];
        w[m] = pa1[m + 2] + pa1[m] - 2.0 * pa1[m + 1];
        a0[m] = pa1[m] - (static_cast<double>(m) - alpha) * pa[m + 1];
    }
}

void adams_solve(const AdamsGrid& g, std::complex<double> c, std::complex<double> beta, double gamma,
                 std::vector<std::complex<double>>& h, std::vector<std::complex<double>>& f) {
    using cd = std::complex<double>;
    const auto N = static_cast<std::size_t>(g.N);
    h.assign(N + 1, cd{});
    f.assign(N + 1, cd{});
    // F(x) = c + (beta + gamma x) x written out in real arithmetic.
    const auto F = [&](double xr, double xi) {
        const double lr = beta.real() + gamma * xr, li = beta.imag() + gamma * xi;
        return cd(c.real() + lr * xr - li * xi, c.imag() + lr * xi + li * xr);
    };
    f[0] = c;
    for (std::size_t n = 0; n < N; ++n) {
        double pr = 0.0, pi = 0.0;
        for (std::size_t j = 0; j <= n; ++j) {
            pr += g.b[n - j] * f[j].real();
            pi += g.b[n - j] * f[j].imag();
        }
        double sr = g.a0[n] * f[0].real(), si = g.a0[n] * f[0].imag();
        for (std::size_t j = 1; j <= n; ++j) {
            sr += g.w[n - j] * f[j].real();
            si += g.w[n - j] * f[j].imag();
        }
        const cd fp = F(g.cb * pr, g.cb * pi);
        h[n + 1] = cd(g.ca * (sr + fp.real()), g.ca * (si + fp.imag()));
        f[n + 1] = F(h[n + 1].real(), h[n + 1].imag());
    }
}

}  // namespace detail

std::complex<double> fractional_riccati_adams_test(double alpha, std::complex<double> c, double lambda, double T, int N) {
    const detail::AdamsGrid g(alpha, T, N);
    std::vector<std::complex<double>> h, f;
    detail::adams_solve(g, c, {-lambda, 0.0}, 0.0, h, f);
    return h.back();
}

std::vector<std::complex<double>> rough_heston_riccati(const RoughHestonParams& p, std::complex<double> a, double T,
                                                       int N) {
    const detail::AdamsGrid g(p.alpha, T, N);
    const std::complex<double> i(0.0, 1.0);
    std::vector<std::complex<double>> h, f;
    detail::adams_solve(g, -0.5 * (a * a + i * a), i * a * p.rho * p.nu - p.lambda, 0.5 * p.nu * p.nu, h, f);
    return h;
}

}  // namespace meridian::pricing
