// Avellaneda-Stoikov (2008) market-making formulas and the paper's own-model simulation. Moved from orderflow-lab
// (ofl::as_quotes etc.) and extended with the AsParams interface of ARCHITECTURE 6.11.
// Units: s and the quotes in price units, t and T in time units, sigma per sqrt(time), k per price unit.
#pragma once
#include <cstdint>

#include <qc/stats.hpp>

namespace meridian::mm {

struct AsParams {
    double gamma, sigma, k, A, T;  // A is carried for the caller; the AS formulas do not use it
};
// Reservation price r = s - q gamma sigma^2 (T - t). Exact floating-point expression, q in order-size units.
[[nodiscard]] double as_reservation(double s, double q, double t, const AsParams&);
// Total spread gamma sigma^2 (T - t) + (2/gamma) ln(1 + gamma/k). Throws std::invalid_argument unless gamma, k > 0.
[[nodiscard]] double as_spread(double t, const AsParams&);

struct AsQuote {
    double bid, ask;  // price units
};
// Quotes r -/+ spread/2. Throws std::invalid_argument unless gamma > 0 and k > 0.
[[nodiscard]] AsQuote as_quotes(double s, double q, double t, double T, double gamma, double sigma, double k);
// Time average over [0,T] of the AS spread: (2/gamma) ln(1+gamma/k) + gamma sigma^2 T / 2.
[[nodiscard]] double as_symmetric_spread(double gamma, double sigma, double k, double T);

// Own-model parameters (paper defaults).
struct AsModelParams {
    double s0 = 100.0, T = 1.0, sigma = 2.0, dt = 0.005, k = 1.5, A = 140.0, gamma = 0.1;
};
struct AsStrategyStats {
    qc::RunningStats pnl, q_final, spread;  // spread: per-path average quoted spread
};
struct AsOwnResult {
    AsStrategyStats inventory, symmetric;
    qc::RunningStats pnl_diff;  // symmetric - inventory, same path
};
// Simulates `paths` paths in blocks of 1024 (stream_id = block, purpose 1, draws u_a, u_b, u_s per step), both
// strategies on identical draws; block results are merged in block order (bitwise independent of `threads`).
[[nodiscard]] AsOwnResult as_own_model(const AsModelParams& p, std::int64_t paths, std::uint64_t seed, unsigned threads);

}  // namespace meridian::mm
