// Shared test helpers: ZI market rigs, the ITCH tap, scripted ITCH files and recording strategies.
#pragma once
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/replay_venue.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/feed/l3_book.hpp"
#include "meridian/feed/itch_codec.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

namespace bttest {
using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;

constexpr Ts kSec = 1'000'000'000;

inline ex::EngineConfig small_engine() { return {1u << 15}; }

inline flow::SimConfig sim_cfg(std::uint64_t seed, Ts horizon, SymbolId id = 1) {
    flow::SimConfig c;
    c.seed = seed, c.horizon = horizon, c.sym = flow::sim_symbol(id);
    return c;
}
inline void add_crowd(flow::MarketSim& sim, std::uint32_t first_id = 1, int n = 3) {
    for (int i = 0; i < n; ++i)
        sim.add_agent(std::make_unique<flow::ZiAgent>(first_id + static_cast<std::uint32_t>(i),
                                                      flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
}

// An engine with one ZI market.
struct Market {
    ex::Engine eng;
    flow::MarketSim sim;
    Market(std::uint64_t seed, Ts horizon) : eng(small_engine()), sim(sim_cfg(seed, horizon), eng) { add_crowd(sim); }
};

// Engine events -> ITCH file, one end_of_command per command (the publisher needs it).
class Tap final : public flow::CommandBoundarySink {
  public:
    Tap(const std::string& path, const std::vector<ex::SymbolSpec>& syms)
        : writer_(path), pub_(syms, [this](std::span<const std::byte> m) { writer_.write(m); }) {}
    void on_event(const ex::Event& e) override { pub_.on_event(e); }
    void on_command_end(Ts) override { pub_.end_of_command(); }
    void flush() { pub_.end_of_command(), writer_.flush(); }

  private:
    feed::ItchFileWriter writer_;
    feed::ItchPublisher pub_;
};

// Runs the ZI market alone for `horizon` and writes its ITCH stream (symbol 1 = locate 2).
inline void record_itch(const std::string& path, std::uint64_t seed, Ts horizon) {
    Market m(seed, horizon);
    Tap tap(path, {m.sim.config().sym});
    m.sim.add_sink(&tap);
    m.sim.run_until(horizon);
    tap.flush();
}

// ---- scripted ITCH ----
class Script {
  public:
    explicit Script(const std::string& path, std::uint16_t locate = 2) : w_(path), loc_(locate) {}
    void add(Ts ts, std::uint64_t ref, char side, std::uint32_t shares, std::uint32_t px4) {
        feed::AddOrder m;
        head(m, ts), m.ref = ref, m.side = side, m.shares = shares, m.px4 = px4;
        std::memcpy(m.stock, "SIM     ", 8);
        put(m);
    }
    void exec(Ts ts, std::uint64_t ref, std::uint32_t shares) {
        feed::OrderExecuted m;
        head(m, ts), m.ref = ref, m.shares = shares, m.match = ++match_;
        put(m);
    }
    void cancel(Ts ts, std::uint64_t ref, std::uint32_t shares) {
        feed::OrderCancel m;
        head(m, ts), m.ref = ref, m.shares = shares;
        put(m);
    }
    void del(Ts ts, std::uint64_t ref) {
        feed::OrderDelete m;
        head(m, ts), m.ref = ref;
        put(m);
    }
    void replace(Ts ts, std::uint64_t old_ref, std::uint64_t new_ref, std::uint32_t shares, std::uint32_t px4) {
        feed::OrderReplace m;
        head(m, ts), m.orig_ref = old_ref, m.new_ref = new_ref, m.shares = shares, m.px4 = px4;
        put(m);
    }
    void flush() { w_.flush(); }

  private:
    template <class M>
    void head(M& m, Ts ts) const {
        m.h.locate = loc_, m.h.ts_ns = static_cast<std::uint64_t>(ts);
    }
    template <class M>
    void put(const M& m) {
        std::byte buf[64];
        const std::size_t n = feed::encode(m, std::span<std::byte>(buf, sizeof buf));
        w_.write(std::span<const std::byte>(buf, n));
    }
    feed::ItchFileWriter w_;
    std::uint16_t loc_;
    std::uint64_t match_ = 0;
};

// Strategy built from lambdas; everything else is a no-op.
struct Scripted final : bt::Strategy {
    std::function<void(bt::OrderSink&)> start;
    std::function<void(std::uint64_t, bt::OrderSink&)> timer;
    std::function<void(const bt::FillReport&, bt::OrderSink&)> fill;
    std::function<void(ClientOrderId, ex::Reject, bt::OrderSink&)> reject;
    std::function<void(ClientOrderId, bt::OrderSink&)> cancelled;
    std::function<void(const ex::BookView&, bt::OrderSink&)> book;
    std::string name() const override { return "scripted"; }
    void on_start(bt::OrderSink& s) override { if (start) start(s); }
    void on_timer(std::uint64_t t, bt::OrderSink& s) override { if (timer) timer(t, s); }
    void on_fill(const bt::FillReport& f, bt::OrderSink& s) override { if (fill) fill(f, s); }
    void on_reject(ClientOrderId c, ex::Reject r, bt::OrderSink& s) override { if (reject) reject(c, r, s); }
    void on_cancel(ClientOrderId c, bt::OrderSink& s) override { if (cancelled) cancelled(c, s); }
    void on_book(const ex::BookView& b, bt::OrderSink& s) override { if (book) book(b, s); }
};

inline ex::NewOrder limit(Side side, Px px, Qty qty, SymbolId sym = 1, ex::Tif tif = ex::Tif::Day) {
    ex::NewOrder n;
    n.sym = sym, n.side = side, n.px = px, n.qty = qty, n.tif = tif;
    return n;
}
inline ex::NewOrder market(Side side, Qty qty, SymbolId sym = 1) {
    ex::NewOrder n;
    n.sym = sym, n.side = side, n.qty = qty, n.type = ex::OrdType::Market, n.tif = ex::Tif::Ioc;
    return n;
}
}  // namespace bttest
