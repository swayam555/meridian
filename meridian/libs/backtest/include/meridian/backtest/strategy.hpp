// Strategy and OrderSink interfaces, run configuration and result (ARCHITECTURE 6.8), plus the built-in demo
// strategies. All callbacks run on the one thread that drives the venue, at the strategy's own clock `sink.now()`.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "meridian/backtest/fees.hpp"
#include "meridian/exchange/book_view.hpp"
#include "meridian/exchange/types.hpp"

namespace meridian::backtest {

// send() stamps owner and cl_id (the returned id) on the order. Everything the strategy sends reaches the exchange
// after an order-entry latency; every answer comes back after an ack / market-data latency.
class OrderSink {
  public:
    virtual ~OrderSink() = default;
    virtual ClientOrderId send(const exchange::NewOrder&) = 0;
    virtual void cancel(ClientOrderId) = 0;
    virtual void modify(ClientOrderId, Px, Qty) = 0;  // new price and TOTAL remaining quantity
    virtual void set_timer(Ts at, std::uint64_t tag) = 0;  // absolute time; a time not after now() fires 1 ns later
    virtual Ts now() const = 0;
};

// fee is in micro tick-lots (see fees.hpp); ts is the exchange time of the fill, not the time the strategy hears of it.
struct FillReport {
    ClientOrderId cl_id = 0;
    Px px = 0;
    Qty qty = 0;
    Side side = Side::Buy;
    bool maker = false;
    Cash fee = 0;
    Ts ts = 0;
    bool order_done = false;
};

class Strategy {
  public:
    virtual ~Strategy() = default;
    [[nodiscard]] virtual std::string name() const = 0;
    virtual void on_start(OrderSink&) {}
    virtual void on_book(const exchange::BookView&, OrderSink&) {}
    // Called by the venues instead of on_book; the default forwards. Multi-symbol strategies override this one.
    virtual void on_book_for(SymbolId, const exchange::BookView& b, OrderSink& s) { on_book(b, s); }
    virtual void on_trade(const exchange::Trade&, OrderSink&) {}
    virtual void on_fill(const FillReport&, OrderSink&) {}
    virtual void on_ack(ClientOrderId, OrderId, OrderSink&) {}  // Accepted, and Replaced after a modify
    virtual void on_reject(ClientOrderId, exchange::Reject, OrderSink&) {}
    virtual void on_cancel(ClientOrderId, OrderSink&) {}  // any cancel of one of our orders, with its reason lost
    virtual void on_timer(std::uint64_t /*tag*/, OrderSink&) {}
    virtual void on_end(OrderSink&) {}
};

struct RunConfig {
    std::uint64_t seed = 1;
    Ts start = 0, end = 0;  // the strategy lives in [start, end]; the market before `start` is warm-up
    Ts equity_sample_ns = 1'000'000'000;
    FeeSchedule fees;
    std::uint32_t strategy_owner = 9000;
    int snapshot_levels = 10;  // depth (per side) of the BookView copy the strategy sees, at most 16
    Px tick_px4 = 100;         // replay only: ITCH price units per tick of the strategy's integer price
};

struct BacktestResult {
    std::vector<std::pair<Ts, double>> equity;  // (time, equity in tick-lots marked to mid)
    std::vector<FillReport> fills;              // in exchange-time order
    std::int64_t orders_sent = 0, cancels = 0, rejects = 0;
    Qty max_abs_position = 0;
    double final_pnl = 0.0;  // equity at `end` (the ledger starts flat with zero cash)
    std::uint64_t hash = 0;  // StateHasher over everything above and the market state: the determinism fingerprint
};

// ---- built-in strategies (tests, demos, the CLI) ----
struct DemoMmConfig {
    Px half_spread_ticks = 2;
    Qty size = 1;
    Qty max_inventory = 5;      // stops quoting the side that would add to |position| beyond this
    Px requote_ticks = 1;       // re-quote when the target moved by at least this much
};
struct DemoTwapConfig {
    Side side = Side::Buy;
    Qty total = 100;
    int slices = 10;
    Ts first_at_offset = 1'000'000'000;  // after on_start
    Ts interval = 1'000'000'000;
};
std::unique_ptr<Strategy> make_demo_mm_naive(const DemoMmConfig&, SymbolId);  // quotes both sides around the mid
std::unique_ptr<Strategy> make_demo_twap(const DemoTwapConfig&, SymbolId);    // market IOC slices on a timer
std::unique_ptr<Strategy> make_idle_strategy();                               // does nothing (differential tests)

}  // namespace meridian::backtest
