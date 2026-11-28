// Built-in strategies for tests, demos and the CLI. Deliberately naive: they exist to exercise the venues.
#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include "meridian/backtest/strategy.hpp"

namespace meridian::backtest {
namespace {
using exchange::NewOrder;

// Quotes bid and ask around the integer mid, one order per side, cancel-and-replace when the target moves.
class DemoMm final : public Strategy {
  public:
    DemoMm(const DemoMmConfig& c, SymbolId sym) : c_(c), sym_(sym) {
        if (c.size < 1 || c.half_spread_ticks < 1 || c.requote_ticks < 1 || c.max_inventory < 1)
            throw std::invalid_argument("demo_mm_naive: bad config");
    }
    std::string name() const override { return "demo_mm_naive"; }

    void on_book_for(SymbolId sym, const exchange::BookView& b, OrderSink& out) override {
        if (sym != sym_) return;
        const Px bid = b.best_bid(), ask = b.best_ask();
        if (bid == kNoPx || ask == kNoPx) return;
        const Px mid = (bid + ask) / 2;
        quote(Side::Buy, mid - c_.half_spread_ticks, out);
        quote(Side::Sell, mid + c_.half_spread_ticks, out);
    }
    void on_ack(ClientOrderId cl, OrderId, OrderSink&) override {
        for (Quote& q : q_)
            if (q.cl == cl) q.acked = true;
    }
    void on_reject(ClientOrderId cl, exchange::Reject, OrderSink&) override { clear(cl); }
    void on_cancel(ClientOrderId cl, OrderSink&) override { clear(cl); }
    void on_fill(const FillReport& f, OrderSink&) override {
        pos_ += f.side == Side::Buy ? f.qty : -f.qty;
        if (f.order_done) clear(f.cl_id);
    }
    [[nodiscard]] Qty position() const { return pos_; }

  private:
    struct Quote {
        ClientOrderId cl = 0;
        Px px = 0;
        bool acked = false, cancelling = false;
    };
    Quote& slot(Side s) { return q_[s == Side::Buy ? 0 : 1]; }
    void clear(ClientOrderId cl) {
        for (Quote& q : q_)
            if (q.cl == cl) q = Quote{};
    }
    void quote(Side s, Px target, OrderSink& out) {
        Quote& q = slot(s);
        if (q.cl != 0) {
            if (q.acked && !q.cancelling && std::llabs(q.px - target) >= c_.requote_ticks) {
                out.cancel(q.cl);
                q.cancelling = true;
            }
            return;
        }
        const Qty after = pos_ + (s == Side::Buy ? c_.size : -c_.size);
        if (std::llabs(after) > c_.max_inventory && std::llabs(after) > std::llabs(pos_)) return;
        NewOrder n;
        n.sym = sym_, n.side = s, n.px = target, n.qty = c_.size;
        q.cl = out.send(n);
        q.px = target;
    }
    DemoMmConfig c_;
    SymbolId sym_;
    Qty pos_ = 0;
    Quote q_[2];
};

// `slices` market IOC orders of total/slices lots (the first one takes the remainder), one per interval.
class DemoTwap final : public Strategy {
  public:
    DemoTwap(const DemoTwapConfig& c, SymbolId sym) : c_(c), sym_(sym) {
        if (c.total < 1 || c.slices < 1 || c.interval < 1 || c.first_at_offset < 1)
            throw std::invalid_argument("demo_twap: bad config");
    }
    std::string name() const override { return "demo_twap"; }
    void on_start(OrderSink& out) override { out.set_timer(out.now() + c_.first_at_offset, 0); }
    void on_timer(std::uint64_t k, OrderSink& out) override {
        const Qty base = c_.total / c_.slices;
        const Qty q = base + (k == 0 ? c_.total - base * c_.slices : 0);
        if (q > 0) {
            NewOrder n;
            n.sym = sym_, n.side = c_.side, n.qty = q;
            n.type = exchange::OrdType::Market, n.tif = exchange::Tif::Ioc;
            out.send(n);
        }
        if (static_cast<int>(k) + 1 < c_.slices) out.set_timer(out.now() + c_.interval, k + 1);
    }
    void on_fill(const FillReport& f, OrderSink&) override { filled_ += f.qty; }
    [[nodiscard]] Qty filled() const { return filled_; }

  private:
    DemoTwapConfig c_;
    SymbolId sym_;
    Qty filled_ = 0;
};

class Idle final : public Strategy {
  public:
    std::string name() const override { return "idle"; }
};

}  // namespace

std::unique_ptr<Strategy> make_demo_mm_naive(const DemoMmConfig& c, SymbolId s) { return std::make_unique<DemoMm>(c, s); }
std::unique_ptr<Strategy> make_demo_twap(const DemoTwapConfig& c, SymbolId s) { return std::make_unique<DemoTwap>(c, s); }
std::unique_ptr<Strategy> make_idle_strategy() { return std::make_unique<Idle>(); }

}  // namespace meridian::backtest
