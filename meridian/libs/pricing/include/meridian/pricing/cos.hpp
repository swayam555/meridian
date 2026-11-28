// Fang-Oosterlee COS pricing of European options from a characteristic function of ln(S_T/S_0).
#pragma once
#include <span>
#include <vector>

#include "meridian/pricing/cf.hpp"

namespace meridian::pricing {

// Truncation interval for Y = ln(S_T/S_0): [c1 - w, c1 + w], w = L sqrt(c2 [+ sqrt(c4)]) (FO 2008 eq. 49 when use_c4).
struct CosConfig {
    int N = 256;
    double L = 12.0;
    bool use_c4 = false;
};

// European price. Puts come from the cosine expansion; calls by put-call parity (C = P + S e^{-qT} - K e^{-rT}),
// which avoids the truncation error of the unbounded call payoff. T is taken from the CF (cf.T()).
[[nodiscard]] double cos_price(const LogCf& cf, double S, double K, double r, double q, bool call,
                               const CosConfig& cfg = {});
// Same for several strikes; the CF is evaluated only N times for the whole strip. Deterministic, single-threaded.
[[nodiscard]] std::vector<double> cos_strip(const LogCf& cf, double S, std::span<const double> K, double r, double q,
                                            bool call, const CosConfig& cfg = {});

}  // namespace meridian::pricing
