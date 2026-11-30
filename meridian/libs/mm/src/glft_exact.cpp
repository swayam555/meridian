// GLFT exact solution: v(t) = exp(-M (T - t)) 1 with M tridiagonal symmetric (Gueant, Lehalle, Fernandez-Tapia 2013).
#include <cmath>
#include <stdexcept>

#include "meridian/mm/glft.hpp"
#include "meridian/numerics/eigen.hpp"

namespace meridian::mm {

GlftExact glft_solve(const GlftParams& p, double T, double t) {
    if (!(T >= t) || !std::isfinite(T) || !std::isfinite(t)) throw std::invalid_argument("glft_solve: need finite T >= t");
    const double alpha = glft_alpha(p), eta = glft_eta(p), tau = T - t;
    const int n = 2 * p.Q + 1;
    numerics::Mat m(n, n);
    for (int i = 0; i < n; ++i) {
        const double q = i - p.Q;
        m(i, i) = alpha * q * q;
        if (i + 1 < n) m(i, i + 1) = m(i + 1, i) = -eta;
    }
    // exp(-M tau) = exp(-lambda_0 tau) exp(-(M - lambda_0 I) tau); the second factor has entries in (0, ~n].
    const double lambda0 = numerics::sym_eigen(m).values.front();
    numerics::Mat a(n, n);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) a(i, j) = -tau * (m(i, j) - (i == j ? lambda0 : 0.0));
    const numerics::Mat e = numerics::expm_sym(a);
    GlftExact out;
    out.t = t;
    out.v.assign(static_cast<std::size_t>(n), 0.0);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) out.v[static_cast<std::size_t>(i)] += e(i, j);
    return out;
}

Quotes glft_exact_quotes(const GlftExact& s, int q, const GlftParams& p) {
    if (q < -p.Q || q > p.Q || s.v.size() != static_cast<std::size_t>(2 * p.Q + 1))
        throw std::invalid_argument("glft_exact_quotes: q outside -Q..Q or solution of a different Q");
    const double c1 = glft_c1(p);
    const auto v = [&](int j) { return s.v[static_cast<std::size_t>(j + p.Q)]; };
    Quotes out{kNoQuote, kNoQuote};
    if (q < p.Q) out.bid_off = std::log(v(q) / v(q + 1)) / p.k + c1;
    if (q > -p.Q) out.ask_off = std::log(v(q) / v(q - 1)) / p.k + c1;
    return out;
}

}  // namespace meridian::mm
