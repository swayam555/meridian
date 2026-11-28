// Shared test helpers: engine construction, market builders, an event counter.
#pragma once
#include <memory>

#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"

namespace flowtest {
using namespace meridian;
using namespace meridian::flow;

constexpr Ts kSec = 1'000'000'000;
inline exchange::EngineConfig small_engine() { return {1u << 16}; }

inline SimConfig sim_config(std::uint64_t seed, Ts horizon) {
    SimConfig c;
    c.seed = seed, c.horizon = horizon, c.sym = sim_symbol();
    return c;
}

struct Counter final : exchange::EventSink {
    std::int64_t accepted = 0, trades = 0, cancelled = 0, unsupported = 0, rejected = 0, traded_lots = 0;
    void on_event(const exchange::Event& e) override {
        using Kind = exchange::Event::Kind;
        accepted += e.kind == Kind::Accepted;
        cancelled += e.kind == Kind::Cancelled;
        rejected += e.kind == Kind::Rejected;
        unsupported += e.kind == Kind::Rejected && e.reject == exchange::Reject::Unsupported;
        if (e.kind == Kind::Trade) ++trades, traded_lots += e.trade.qty;
    }
};
}  // namespace flowtest
