// Total-variance surface from raw-SVI slices, Dupire local variance in total variance (Gatheral), local-vol Monte Carlo.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

#include "meridian/pricing/svi.hpp"

namespace meridian::pricing {

// w(k, T), k = ln(K / F_T). Slices at ascending maturities T_i; w is LINEAR IN T between slices (all k-derivatives too);
// for T < T_0 the first slice is scaled by T / T_0 (so w(k, 0) = 0); beyond the last slice the last segment's linear
// interpolation is extended (extrapolation: use with care).
class TotalVarianceSurface {
  public:
    TotalVarianceSurface(std::vector<double> T, std::vector<SviRaw> slices);  // std::invalid_argument if not ascending/empty
    [[nodiscard]] double w(double k, double T) const;
    [[nodiscard]] double dw_dT(double k, double T) const;
    [[nodiscard]] double dw_dk(double k, double T) const;
    [[nodiscard]] double d2w_dk2(double k, double T) const;
    [[nodiscard]] const std::vector<double>& maturities() const { return T_; }

  private:
    struct Seg {
        std::size_t lo, hi;   // slice indices; lo == hi means "scale slice lo by T / T_lo"
        double wlo, whi;      // weights on the two slices
        double dlo, dhi;      // d(weight)/dT
    };
    [[nodiscard]] Seg locate(double T) const;
    std::vector<double> T_;
    std::vector<SviRaw> s_;
};

// Dupire local variance in total-variance form (Gatheral, The Volatility Surface, 2006):
//   sigma_loc^2 = dw/dT / (1 - (k/w) w_k + 1/4 (-1/4 - 1/w + k^2/w^2) w_k^2 + 1/2 w_kk).
// Returns NaN when the denominator is <= 0 or w <= 0 (butterfly arbitrage / expiry); the value may be negative where
// dw/dT < 0 (calendar arbitrage). Requires T > 0.
[[nodiscard]] double dupire_local_var(const TotalVarianceSurface& s, double k, double T);

struct McEstimate {
    double price, se;
};
// Local-vol Monte Carlo under dS/S = (r - q) dt + sigma_loc(ln(S/F_t), t) dW with log-Euler steps on X = ln(S/F_t):
// X += -sigma^2 dt/2 + sigma sqrt(dt) Z, sigma^2 = dupire_local_var at (X_i, (i + 1/2) dt) clamped to [1e-8, 25]
// (NaN -> floor). Discounted European payoff averaged over `paths` (blocks of 1024 paths, one Philox stream per block,
// reduced in block order: the result is bit-identical for every `threads`). The same paths price every strike.
[[nodiscard]] std::vector<McEstimate> local_vol_mc_strip(const TotalVarianceSurface& s, double S,
                                                         std::span<const double> K, double T, double r, double q,
                                                         bool call, int paths, int steps, std::uint64_t seed,
                                                         unsigned threads);
// One strike. se (if not null) receives the standard error.
[[nodiscard]] double local_vol_mc_price(const TotalVarianceSurface& s, double S, double K, double T, double r, double q,
                                        bool call, int paths, int steps, std::uint64_t seed, unsigned threads,
                                        double* se = nullptr);

}  // namespace meridian::pricing
