// SimVenue: the strategy trades inside flow::MarketSim. Its orders enter the real Engine at send time + order-entry
// latency (as injected commands); every engine event reaches the strategy after a market-data or ack latency, the
// book as a delayed BookView snapshot copy of the post-command state.
//
// Timeline contract (exact, not approximate): the venue advances the simulator in lock-step windows no longer than
// min(min_market_data, min_ack) of the latency model, so every delivery to the strategy is processed when the
// simulation clock equals its delivery time and every order the strategy sends is injected at exactly its arrival
// time. Orders, answers and market data keep their order (a later message never overtakes an earlier one).
#pragma once
#include <vector>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/flow/market_sim.hpp"

namespace meridian::backtest {

// The simulator runs to `cfg.start` first (market only), then the strategy starts. cfg.end is clamped to the horizon.
// The strategy's owner id must not be an agent id of the simulator. Throws std::invalid_argument on a bad config.
BacktestResult run_sim(const RunConfig&, flow::MarketSim&, exchange::Engine&, SymbolId, Strategy&, LatencyModel&);

// Several simulators (one symbol each) share one engine and one clock. Their per-command records are merged by
// core::DeterministicMerger in (ts, simulator index, seq) order. `syms[i]` is the symbol of `sims[i]`.
BacktestResult run_sim_multi(const RunConfig&, std::vector<flow::MarketSim*> sims, exchange::Engine&,
                             std::vector<SymbolId> syms, Strategy&, LatencyModel&);

}  // namespace meridian::backtest
