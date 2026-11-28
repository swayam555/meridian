#include "meridian/backtest/sim_venue.hpp"

namespace meridian::backtest {

BacktestResult run_sim(const RunConfig& cfg, flow::MarketSim& sim, exchange::Engine& eng, SymbolId sym, Strategy& s,
                       LatencyModel& lat) {
    return run_sim_multi(cfg, {&sim}, eng, {sym}, s, lat);
}

}  // namespace meridian::backtest
