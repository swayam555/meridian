// Gueant-Lehalle-Fernandez-Tapia (2013) market making with an inventory bound, and the Gueant (2017) closed-form
// approximation. Order size is 1 (inventory q counts order sizes), depths are in price units, A is per time unit,
// k per price unit, sigma per sqrt(time). Verified formulas: research/01 section 3.2.
//
//   alpha = k gamma sigma^2 / 2,  eta = A (1 + gamma/k)^-(1 + k/gamma)
//   v_q' = alpha q^2 v_q - eta (v_{q-1} + v_{q+1}),  v_q(T) = 1,  v_{+-(Q+1)} = 0   =>   v(t) = exp(-M (T - t)) 1
//   delta^b(q) = ln(v_q / v_{q+1}) / k + c1,  delta^a(q) = ln(v_q / v_{q-1}) / k + c1,  c1 = ln(1 + gamma/k) / gamma
//   closed form: delta^b = c1 + (2q+1)/2 c2, delta^a = c1 - (2q-1)/2 c2,
//                c2 = sqrt(gamma sigma^2 / (2 k A) (1 + gamma/k)^(1 + k/gamma))   (c2 -> 0 as gamma -> 0)
#pragma once
#include <limits>
#include <vector>

namespace meridian::mm {

struct GlftParams {
    double gamma, sigma, k, A;
    int Q;  // inventory bounds -Q..Q
};
// Distances from mid in price units; +inf = no quote on that side.
struct Quotes {
    double bid_off, ask_off;
};
inline constexpr double kNoQuote = std::numeric_limits<double>::infinity();

// All throw std::invalid_argument unless gamma, k, A > 0, sigma >= 0 (finite) and Q >= 1.
[[nodiscard]] double glft_c1(const GlftParams&);
[[nodiscard]] double glft_c2(const GlftParams&);
[[nodiscard]] double glft_alpha(const GlftParams&);
[[nodiscard]] double glft_eta(const GlftParams&);
// Closed form for any real q. No bid at q >= Q, no ask at q <= -Q (the bound).
[[nodiscard]] Quotes glft_closed_form(double q, const GlftParams&);

struct GlftExact {
    std::vector<double> v;  // v_q(t) up to a common positive factor (exp(lambda_0 (T - t)) removed); index q + Q
    double t;
};
// w = exp(-M (T - t)) 1 by numerics::expm_sym (M is symmetric), computed on M - lambda_min I so nothing overflows.
// Only the ratios of v enter the quotes, so the common factor is irrelevant. Throws unless T >= t.
[[nodiscard]] GlftExact glft_solve(const GlftParams&, double T, double t);
// q in -Q..Q (std::invalid_argument outside). No bid at q = Q, no ask at q = -Q.
[[nodiscard]] Quotes glft_exact_quotes(const GlftExact&, int q, const GlftParams&);

}  // namespace meridian::mm
