// Shared helpers of the signal tests: a simulated order-flow market, event capture, and a strategy run.
#pragma once
#include <memory>
#include <vector>

#include "meridian/alpha/signal_strategy.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

namespace sigtest {
using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;
constexpr Ts kSec = 1'000'000'000;

// Zero-intelligence limit / market agents plus self-exciting noise takers (persistent order flow).
inline void add_crowd(flow::MarketSim& sim) {
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(10, flow::NoiseTakerConfig{0.3, 1, 3, 0.5, 1.0, 0.5}));
}
inline flow::SimConfig sim_cfg(std::uint64_t seed, Ts horizon) {
    flow::SimConfig c;
    c.seed = seed, c.horizon = horizon, c.sym = flow::sim_symbol(1, 10'000);
    return c;
}

struct Captured {
    ex::SymbolSpec spec;
    std::vector<ex::Event> events;
};
inline Captured capture(std::uint64_t seed, Ts horizon) {
    ex::Engine eng(ex::EngineConfig{1u << 15});
    flow::MarketSim sim(sim_cfg(seed, horizon), eng);
    add_crowd(sim);
    ex::VectorSink sink;
    sim.add_sink(&sink);
    sim.run_until(horizon);
    return Captured{sim.config().sym, std::move(sink.events)};
}

// Runs the signal strategy on a fresh market of the given seed; strategy time is [0, horizon].
inline bt::BacktestResult run_signal(const alpha::SignalConfig& cfg, const std::shared_ptr<const alpha::SignalModel>& model,
                                     std::uint64_t seed, Ts horizon, Ts equity_dt = kSec) {
    ex::Engine eng(ex::EngineConfig{1u << 15});
    flow::MarketSim sim(sim_cfg(seed, horizon), eng);
    add_crowd(sim);
    auto strat = alpha::make_signal_strategy(cfg, 1, model);
    auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
    bt::RunConfig rc;
    rc.seed = seed, rc.start = 0, rc.end = horizon, rc.equity_sample_ns = equity_dt;
    return bt::run_sim(rc, sim, eng, 1, *strat, *lat);
}

// Position, cash (tick-lots) and fees recomputed from the fill list alone.
struct FillBook {
    Qty pos = 0;
    Cash cash = 0;
    std::int64_t fees = 0;
};
inline FillBook replay(const bt::BacktestResult& r) {
    FillBook b;
    for (const auto& f : r.fills) {
        const Qty q = f.side == Side::Buy ? f.qty : -f.qty;
        b.pos += q, b.cash -= q * f.px, b.fees += f.fee;
    }
    return b;
}
}  // namespace sigtest
