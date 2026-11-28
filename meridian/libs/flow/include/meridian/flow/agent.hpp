// The agent interface of MarketSim, plus the command-boundary hook used by the market statistics.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/exchange/book_view.hpp"
#include "meridian/exchange/types.hpp"

namespace meridian::flow {

inline constexpr Ts kNever = std::numeric_limits<Ts>::max();

// `book` is the state before any command of this act(); `rng` is the agent's own stream.
struct AgentContext {
    Ts now = 0;
    const exchange::BookView* book = nullptr;
    Px fundamental = 0;                // rounded to a tick
    qc::RngStream* rng = nullptr;
    double fundamental_exact = 0.0;    // in ticks, unrounded
    SymbolId sym = 0;
};

// An agent's id is its OwnerId: the simulator stamps it on every New / Cancel / Modify the agent emits, and calls
// on_event for every event the agent owns (as order owner, taker or maker). on_event must not submit anything.
class Agent {
  public:
    virtual ~Agent() = default;
    virtual std::uint32_t id() const = 0;
    virtual Ts next_wakeup(Ts now, qc::RngStream&) = 0;  // a Poisson, Hawkes or fixed clock; kNever to stop
    virtual void act(const AgentContext&, std::vector<exchange::Command>& out) = 0;
    virtual void on_event(const exchange::Event&) {}
    // Volatility (ticks / sqrt(s)) this agent wants the common fundamental to have; see SimConfig.
    virtual double fundamental_vol() const { return 0.0; }
};

// An event sink that is also told when one command has been fully processed (the book is then consistent).
class CommandBoundarySink : public exchange::EventSink {
  public:
    virtual void on_command_end(Ts ts) = 0;
};

// now + seconds, at least 1 ns later.
inline Ts after_seconds(Ts now, double seconds) {
    const double ns = seconds * 1e9;
    if (!(ns < 4e18)) return kNever;
    return now + std::max<Ts>(1, static_cast<Ts>(std::llround(ns)));
}

inline exchange::Command limit_order(SymbolId sym, Side side, Px px, Qty qty, ClientOrderId cl = 0,
                                     exchange::Tif tif = exchange::Tif::Day) {
    exchange::Command c;
    c.n.sym = sym, c.n.side = side, c.n.px = px, c.n.qty = qty, c.n.cl_id = cl, c.n.tif = tif;
    return c;
}
inline exchange::Command market_order(SymbolId sym, Side side, Qty qty) {
    exchange::Command c;
    c.n.sym = sym, c.n.side = side, c.n.qty = qty;
    c.n.type = exchange::OrdType::Market, c.n.tif = exchange::Tif::Ioc;
    return c;
}
inline exchange::Command cancel_order(SymbolId sym, OrderId id) {
    exchange::Command c;
    c.kind = exchange::Command::Kind::Cancel;
    c.c.sym = sym, c.c.id = id;
    return c;
}

}  // namespace meridian::flow
