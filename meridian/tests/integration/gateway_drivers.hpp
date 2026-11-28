// Drivers on top of WireClient: WireStrategy runs a backtest::Strategy over the gateway (it is the OrderSink), WireZi
// runs a flow::ZiAgent policy.
#pragma once
#include <map>

#include "gateway_sink.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/flow/agents.hpp"

namespace meridian::wire {

// Drives a backtest::Strategy over the wire. Time is wall time in ns since start(). Cancels and modifies of orders
// that are not acknowledged yet are answered locally with UnknownOrder.
class WireStrategy final : public WireClient, public backtest::OrderSink {
  public:
    WireStrategy(std::uint16_t port, OwnerId owner, const gw::SessionConfig& cfg, backtest::Strategy& s)
        : WireClient(port, owner, cfg), strat_(s) {}

    ClientOrderId send(const ex::NewOrder& n) override {
        if (stopping_) return 0;
        gw::NewOrderMsg m;
        m.sym = n.sym, m.side = n.side, m.type = n.type, m.tif = n.tif, m.px = n.px, m.qty = n.qty, m.flags = n.flags;
        return send_new(m);
    }
    void cancel(ClientOrderId cl) override {
        if (const auto it = id_of_.find(cl); it != id_of_.end()) cancel_order(it->second);
        else strat_.on_reject(cl, ex::Reject::UnknownOrder, *this);
    }
    void modify(ClientOrderId cl, Px px, Qty qty) override {
        if (const auto it = id_of_.find(cl); it != id_of_.end()) modify_order(it->second, px, qty);
        else strat_.on_reject(cl, ex::Reject::UnknownOrder, *this);
    }
    void set_timer(Ts at, std::uint64_t tag) override { timers_.emplace(std::max(at, now() + 1), tag); }
    Ts now() const override { return static_cast<Ts>(qc::now_ns() - t0_); }

    void run_for(std::chrono::milliseconds how_long) {
        t0_ = qc::now_ns();
        strat_.on_start(*this);
        const Ts end = how_long.count() * 1'000'000;
        while (now() < end && poll(std::chrono::milliseconds(2))) {
            while (!timers_.empty() && timers_.begin()->first <= now()) {
                const auto tag = timers_.begin()->second;
                timers_.erase(timers_.begin());
                strat_.on_timer(tag, *this);
            }
        }
        stopping_ = true;
        strat_.on_end(*this);
    }
    [[nodiscard]] Qty position() const noexcept { return pos_; }
    [[nodiscard]] Qty max_abs_position() const noexcept { return max_pos_; }
    // Mark-to-mid PnL in tick-lots (no fees: the gateway charges none).
    [[nodiscard]] double pnl() const {
        const Px bid = book.best_bid(2), ask = book.best_ask(2);
        const double mid = bid == kNoPx || ask == kNoPx ? 0.0 : 0.005 * static_cast<double>(bid + ask);
        return cash_ + static_cast<double>(pos_) * (mid > 0 ? mid : 100.0);
    }

  private:
    void on_book(const ex::BookView& b) override {
        if (!stopping_) strat_.on_book_for(1, b, *this);
    }
    void on_ack(const gw::AckMsg& m) override {
        id_of_[m.cl_id] = m.order_id;
        strat_.on_ack(m.cl_id, m.order_id, *this);
    }
    void on_reject(ClientOrderId cl, ex::Reject why) override { strat_.on_reject(cl, why, *this); }
    void on_replaced(const gw::ReplaceAckMsg& m) override {
        if (const auto it = own_.find(m.order_id); it != own_.end()) strat_.on_ack(it->second.cl, m.order_id, *this);
    }
    void on_cancelled(const gw::CancelAckMsg& m) override {
        if (m.leaves == 0) strat_.on_cancel(m.cl_id, *this);
    }
    void on_fill(const gw::FillMsg& m, const Own& o) override {
        const Qty sgn = m.side == Side::Buy ? 1 : -1;
        pos_ += sgn * m.qty;
        cash_ -= static_cast<double>(sgn * m.qty * m.px);
        max_pos_ = std::max(max_pos_, pos_ < 0 ? -pos_ : pos_);
        backtest::FillReport f;
        f.cl_id = o.cl, f.px = m.px, f.qty = m.qty, f.side = m.side, f.maker = (m.flags & gw::kFillMaker) != 0;
        f.ts = now(), f.order_done = (m.flags & gw::kFillDone) != 0;
        strat_.on_fill(f, *this);
    }

    backtest::Strategy& strat_;
    std::unordered_map<ClientOrderId, OrderId> id_of_;  // lookup only
    std::multimap<Ts, std::uint64_t> timers_;
    std::uint64_t t0_ = 0;
    Qty pos_ = 0, max_pos_ = 0;
    double cash_ = 0.0;
};

// A flow::ZiAgent policy on the wire: Poisson wake-ups in wall time scaled by `speed`, the book from market data.
class WireZi final : public WireClient {
  public:
    WireZi(std::uint16_t port, OwnerId owner, const gw::SessionConfig& cfg, std::uint64_t seed, double speed,
           const flow::ZiConfig& zi = {2.0, 0.4, 0.1, 10, 1})
        : WireClient(port, owner, cfg), agent_(owner, zi),
          rng_(core::make_stream(seed, owner, core::RngPurpose::Agent)), speed_(speed) {}

    void run_for(std::chrono::milliseconds how_long) {
        const std::uint64_t t0 = qc::now_ns();
        const auto sim_now = [&] { return static_cast<Ts>(static_cast<double>(qc::now_ns() - t0) * speed_); };
        const Ts end = static_cast<Ts>(static_cast<double>(how_long.count()) * 1e6 * speed_);
        Ts wake = agent_.next_wakeup(0, rng_);
        std::vector<ex::Command> out;
        L3View view(book, 1, 100);
        while (sim_now() < end) {
            if (!poll(std::chrono::milliseconds(2))) return;
            for (int burst = 0; burst < 64 && wake <= sim_now(); ++burst) {
                const ex::BookView bv(&view);
                flow::AgentContext ctx;
                ctx.now = wake, ctx.book = &bv, ctx.fundamental = 100, ctx.rng = &rng_, ctx.sym = 1;
                out.clear();
                agent_.act(ctx, out);
                for (const auto& c : out) submit(c);
                wake = agent_.next_wakeup(wake, rng_);
            }
        }
    }

  private:
    void submit(const ex::Command& c) {
        if (c.kind == ex::Command::Kind::Cancel) return cancel_order(c.c.id);
        gw::NewOrderMsg m;
        m.sym = 1, m.side = c.n.side, m.type = c.n.type, m.tif = c.n.tif, m.px = c.n.px, m.qty = c.n.qty;
        send_new(m);
    }
    void event(ex::Event e) {
        e.owner = owner_;
        agent_.on_event(e);
    }
    void on_ack(const gw::AckMsg& m) override {
        ex::Event e;
        e.kind = ex::Event::Kind::Accepted, e.id = m.order_id, e.px = m.px;
        event(e);
    }
    void on_cancelled(const gw::CancelAckMsg& m) override {
        ex::Event e;
        e.kind = ex::Event::Kind::Cancelled, e.id = m.order_id, e.leaves = m.leaves;
        event(e);
    }
    void on_fill(const gw::FillMsg& m, const Own&) override {
        if (!(m.flags & gw::kFillDone)) return;
        ex::Event e;
        e.kind = ex::Event::Kind::Trade;
        e.trade.maker = m.order_id, e.trade.maker_owner = owner_, e.trade.maker_done = true;
        event(e);
    }

    flow::ZiAgent agent_;
    qc::RngStream rng_;
    double speed_;
};

}  // namespace meridian::wire
