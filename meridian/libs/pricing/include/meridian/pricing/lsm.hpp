// Longstaff-Schwartz least-squares Monte Carlo under Black-Scholes: American put and 2-asset Bermudan max-call.
#pragma once
#include <cstdint>
#include <span>

namespace meridian::pricing {

struct LsmConfig {
    int paths = 100000;  // regression paths; the same number of pricing paths when independent_pricing_paths
    int steps = 50;      // exercise dates t_i = i T / steps, i = 1..steps (American put only)
    int basis_degree = 3;  // polynomial degree in S/K (American put only), 1..6
    bool antithetic = true;
    std::uint64_t seed = 1;
    unsigned threads = 1;
    bool independent_pricing_paths = true;
};

struct McPrice {
    double price, se;  // se is the standard error of the mean over independent samples (antithetic pairs)
};

// American put approximated by `steps` exercise dates, plus immediate exercise at t = 0 (taken when the payoff beats
// the Monte Carlo estimate of continuing; then price = payoff, se = 0). Regression on in-the-money paths only.
// With independent pricing paths the stored policy is applied to fresh paths, so the estimate is low-biased.
// Results are bit-identical for every `threads`. Throws std::invalid_argument on bad inputs.
[[nodiscard]] McPrice lsm_american_put(double S, double K, double T, double r, double q, double sigma,
                                       const LsmConfig& cfg = {});

// Bermudan call on max(S1, S2), exercisable at i T / exercise_dates, i = 1..exercise_dates (not at t = 0).
// S0 must have 2 entries; both assets share q and sigma; corr in [-1, 1] is the driver correlation.
// Basis (in S/K): 1, S1, S2, S1^2, S2^2, S1 S2, max, max^2. cfg.steps and cfg.basis_degree are ignored.
[[nodiscard]] McPrice lsm_bermudan_max_call(std::span<const double> S0, double K, double T, double r, double q,
                                            double sigma, double corr, int exercise_dates, const LsmConfig& cfg = {});

}  // namespace meridian::pricing
