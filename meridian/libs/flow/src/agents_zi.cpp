// Zero-intelligence agent and the shared resting-order tracker.
#include <stdexcept>

#include "meridian/flow/agents.hpp"

namespace meridian::flow {

namespace detail {
void LiveOrders::add(OrderId id) {
    if (pos_.emplace(id, ids_.size()).second) ids_.push_back(id);
}
void LiveOrders::remove(OrderId id) {
    const auto it = pos_.find(id);
    if (it == pos_.end()) return;
    const std::size_t i = it->second;
    pos_.erase(it);
    if (i + 1 != ids_.size()) {
        ids_[i] = ids_.back();
        pos_[ids_[i]] = i;
    }
    ids_.pop_back();
}
void LiveOrders::on_event(const exchange::Event& e, OwnerId self) {
    using Kind = exchange::Event::Kind;
    if (e.kind == Kind::Trade) {
        if (e.trade.maker_owner == self && e.trade.maker_done) remove(e.trade.maker);
        if (e.trade.taker_owner == self && e.trade.taker_done) remove(e.trade.taker);
    } else if (e.owner != self) {
        return;
    } else if (e.kind == Kind::Accepted) {
        if (e.px != kNoPx) add(e.id);  // market orders carry no price and never rest
    } else if (e.kind == Kind::Cancelled && e.leaves == 0) {
        remove(e.id);
    }
}
}  // namespace detail

ZiAgent::ZiAgent(std::uint32_t id, const ZiConfig& c) : id_(id), cfg_(c) {
    if (!(c.limit_rate > 0.0) || !(c.market_rate >= 0.0) || !(c.cancel_rate >= 0.0) || c.max_depth_ticks < 1 ||
        c.size < 1)
        throw std::invalid_argument("ZiAgent: bad config");
}

double ZiAgent::total_rate() const noexcept {
    return 2.0 * (cfg_.limit_rate + cfg_.market_rate) + cfg_.cancel_rate * static_cast<double>(live_.size());
}

Ts ZiAgent::next_wakeup(Ts now, qc::RngStream& rng) {
    sched_rate_ = total_rate();
    return after_seconds(now, rng.exponential() / sched_rate_);
}

void ZiAgent::act(const AgentContext& ctx, std::vector<exchange::Command>& out) {
    // Thinning: the pending clock was drawn with sched_rate_. Between wake-ups orders can only disappear (fills),
    // so a cancel draw that points past the current list is a null event, which keeps every rate exact.
    double u = ctx.rng->uniform() * sched_rate_;
    const double l = cfg_.limit_rate, m = cfg_.market_rate;
    if (u < 2.0 * l) {
        const Side side = u < l ? Side::Buy : Side::Sell;
        const auto k = static_cast<Px>(ctx.rng->uniform_int(1, cfg_.max_depth_ticks));
        const Px opp = side == Side::Buy ? ctx.book->best_ask() : ctx.book->best_bid();
        const Px own = side == Side::Buy ? ctx.book->best_bid() : ctx.book->best_ask();
        const Px sgn = side == Side::Buy ? -1 : 1;
        Px px;
        if (opp != kNoPx) px = opp + sgn * k;
        else if (own != kNoPx) px = own + sgn * (k - 1);
        else px = ctx.fundamental + sgn * k;
        out.push_back(limit_order(ctx.sym, side, px, cfg_.size));
        return;
    }
    u -= 2.0 * l;
    if (u < 2.0 * m) {
        out.push_back(market_order(ctx.sym, u < m ? Side::Buy : Side::Sell, cfg_.size));
        return;
    }
    u -= 2.0 * m;
    if (cfg_.cancel_rate > 0.0) {
        const auto i = static_cast<std::size_t>(u / cfg_.cancel_rate);
        if (i < live_.size()) out.push_back(cancel_order(ctx.sym, live_.at(i)));
    }
}

}  // namespace meridian::flow
