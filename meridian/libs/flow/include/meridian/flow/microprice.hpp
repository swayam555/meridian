// Queue imbalance and the Stoikov (2018) microprice: expected future mid given imbalance and spread.
#pragma once
#include <vector>

#include "meridian/exchange/engine.hpp"
#include "meridian/flow/agent.hpp"

namespace meridian::flow {

[[nodiscard]] double queue_imbalance(Qty bid, Qty ask) noexcept;  // (b - a)/(b + a); 0 if both are 0

// State = (imbalance bucket i of [-1,1], spread s = 1..n_spread ticks, larger spreads clamped);
// index (s-1) * n_imb + i. All adjustments are in ticks.
struct MicropriceModel {
    int n_imb = 0, n_spread = 0;
    std::vector<double> g1;      // expected mid change at the next mid move
    std::vector<double> g_star;  // sum of `iters` terms g1 + B g1 + ... + B^(iters-1) g1
    double last_increment = 0.0; // max |last term added|, the convergence measure
};
// Row t describes the state at observation t; next_mid_change[t] is mid(t+1) - mid(t), and row t+1 is the next
// state (the last row only serves as a target). symmetrise adds the mirrored sample (bid <-> ask, change negated),
// as in the paper; without it g_star carries the sample's mean drift once per term.
// Throws std::invalid_argument on size mismatch, fewer than 2 rows or bad sizes.
MicropriceModel microprice_fit(const std::vector<double>& imbalance, const std::vector<int>& spread_ticks,
                               const std::vector<double>& next_mid_change, int n_imb = 10, int n_spread = 2,
                               int iters = 6, bool symmetrise = true);
// mid + g_star, linearly interpolated between imbalance bucket centres.
double microprice(const MicropriceModel&, double mid, double imbalance, int spread_ticks);

// Records (imbalance, spread, next mid change) at every change of the best quotes.
class QuoteRecorder final : public CommandBoundarySink {
  public:
    QuoteRecorder(SymbolId sym, const exchange::Engine& e) : sym_(sym), engine_(e) {}
    void on_event(const exchange::Event&) override {}
    void on_command_end(Ts) override;
    std::vector<double> imbalance, next_mid_change;
    std::vector<int> spread;

  private:
    SymbolId sym_;
    const exchange::Engine& engine_;
    Px bid_ = kNoPx, ask_ = kNoPx;
    Qty bq_ = 0, aq_ = 0;
};

}  // namespace meridian::flow
