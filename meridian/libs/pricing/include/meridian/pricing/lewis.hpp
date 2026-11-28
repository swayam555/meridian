// Lewis (2001) single-integral option formula, evaluated by composite Gauss-Legendre quadrature on [0, inf).
#pragma once
#include "meridian/pricing/cf.hpp"

namespace meridian::pricing {

// C = e^{-rT} [ F - sqrt(F K)/pi * Int_0^inf Re[e^{iuk} phi_c(u - i/2)] / (u^2 + 1/4) du ], F = S e^{(r-q)T},
// k = ln(F/K), phi_c the CF of ln(S_T/F). Puts by put-call parity. `tol` is the absolute size at which the tail of the
// integral is cut (panels of width 1 until three in a row are below tol/100). Needs the CF analytic on Im u = -1/2:
// Heston with E[S_T^{3/2}] finite, BS, Merton, CGMY with M > 1.5. Unreliable for slowly decaying CFs (VG at
// short T: about 3e-7 off), where the COS engine should be used instead.
[[nodiscard]] double lewis_price(const LogCf& cf, double S, double K, double r, double q, bool call, double tol = 1e-12);

}  // namespace meridian::pricing
