#include "meridian/mm/mm_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/exchange/book_view.hpp"
#include "meridian/mm/glft.hpp"

namespace meridian::mm {
namespace {
constexpr double kNs = 1e-9;
using backtest::OrderSink;
}  // namespace

MmStrategy::MmStrategy(const MmConfig& c, SymbolId sym)
    : cfg_(c), sym_(sym), vol_(c.sigma_est_halflife_s > 0 ? c.sigma_est_halflife_s : 1.0, c.sigma0 > 0 ? c.sigma0 : 1.0, 60.0) {
    if (!(c.gamma > 0.0) || !(c.k > 0.0) || !(c.A > 0.0) || c.max_inv < 1 || c.size < 1 || c.size > c.max_inv ||
        c.requote_ns < 1 || !(c.sigma_est_halflife_s > 0.0) || c.min_half_spread_ticks < 1 || !(c.horizon_s > 0.0) || !(c.sigma0 > 0.0))
        throw std::invalid_argument("MmStrategy: bad config");
}

std::string MmStrategy::name() const {
    switch (cfg_.model) {
        case MmConfig::Model::Symmetric: return "mm_symmetric";
        case MmConfig::Model::AvellanedaStoikov: return "mm_as";
        default: return "mm_glft";
    }
}

MmStrategy::Slot* MmStrategy::by_cl(ClientOrderId cl) {
    for (Slot& s : slot_)
        if (s.cl == cl && cl != 0) return &s;
    return nullptr;
}

// Integrates the position over [last_ts_, now] (the position is constant between events).
void MmStrategy::advance(Ts now) {
    if (!started_) return;
    const double dt = static_cast<double>(now - last_ts_) * kNs;
    if (dt > 0) {
        const double q = static_cast<double>(pos_);
        area_ += q * dt, area2_ += q * q * dt, area_abs_ += std::fabs(q) * dt, span_ += dt;
        last_ts_ = now;
    }
}

void MmStrategy::on_start(OrderSink& out) {
    started_ = true;
    start_ = last_ts_ = out.now();
}

void MmStrategy::markouts(Ts now, double mid) {
    while (m1_ < fills_.size() && fills_[m1_].ts + 1'000'000'000 <= now) {
        mo1_sum_ += fills_[m1_].sign * (mid - fills_[m1_].px), ++st_.markout_1s_n, ++m1_;
    }
    while (m10_ < fills_.size() && fills_[m10_].ts + 10'000'000'000 <= now) {
        mo10_sum_ += fills_[m10_].sign * (mid - fills_[m10_].px), ++st_.markout_10s_n, ++m10_;
    }
}

void MmStrategy::on_book_for(SymbolId sym, const exchange::BookView& b, OrderSink& out) {
    if (sym != sym_ || b.best_bid() == kNoPx || b.best_ask() == kNoPx) return;
    const Ts now = out.now();
    advance(now);
    const double mid = 0.5 * static_cast<double>(b.best_bid() + b.best_ask());
    vol_.update(now, mid);
    markouts(now, mid);
    const bool throttled = last_quote_ >= 0 && now - last_quote_ < cfg_.requote_ns;

    const double sigma = std::fmax(vol_.sigma(), 1e-6);
    const double q = static_cast<double>(pos_) / static_cast<double>(cfg_.size);
    double bid_t, ask_t;
    if (cfg_.model == MmConfig::Model::Glft) {
        const GlftParams gp{cfg_.gamma, sigma, cfg_.k, cfg_.A, std::max(1, cfg_.max_inv / static_cast<int>(cfg_.size))};
        const Quotes qt = glft_closed_form(q, gp);
        bid_t = mid - qt.bid_off, ask_t = mid + qt.ask_off;
    } else {
        const double h = cfg_.horizon_s, s2 = cfg_.gamma * sigma * sigma * h;
        const double spread = s2 + (2.0 / cfg_.gamma) * std::log1p(cfg_.gamma / cfg_.k);
        const double r = cfg_.model == MmConfig::Model::AvellanedaStoikov ? mid - q * s2 : mid;
        bid_t = r - 0.5 * spread, ask_t = r + 0.5 * spread;
    }
    const bool want_bid = pos_ + cfg_.size <= cfg_.max_inv && std::isfinite(bid_t);
    const bool want_ask = -pos_ + cfg_.size <= cfg_.max_inv && std::isfinite(ask_t);
    const double mh = static_cast<double>(cfg_.min_half_spread_ticks);
    // Rounded outward, kept min_half_spread from the mid, and strictly inside the opposite touch (post-only).
    Px bid = static_cast<Px>(std::floor(std::fmin(bid_t, mid - mh)));
    Px ask = static_cast<Px>(std::ceil(std::fmax(ask_t, mid + mh)));
    bid = std::min(bid, b.best_ask() - 1), ask = std::max(ask, b.best_bid() + 1);
    bid = std::max<Px>(bid, 1);
    if (want_bid) refresh(Side::Buy, true, bid, now, out);
    else refresh(Side::Buy, false, 0, now, out);
    if (want_ask) refresh(Side::Sell, true, ask, now, out);
    else refresh(Side::Sell, false, 0, now, out);
    if (!throttled) last_quote_ = now;
}

void MmStrategy::refresh(Side side, bool quote, Px target, Ts now, OrderSink& out) {
    Slot& s = slot(side);
    const bool throttled = last_quote_ >= 0 && now - last_quote_ < cfg_.requote_ns;
    if (s.st == St::Idle) {
        if (!quote) return;
        exchange::NewOrder n;
        n.sym = sym_, n.side = side, n.px = target, n.qty = cfg_.size, n.flags = exchange::kPostOnly;
        s.cl = out.send(n);
        s.st = St::Pending, s.px = target, s.leaves = cfg_.size;
        ++st_.orders;
        return;
    }
    if (s.st != St::Live || throttled) return;
    if (!quote) {
        out.cancel(s.cl);
        s.st = St::Cancelling;
        ++st_.cancels;
    } else if (target != s.px) {
        out.modify(s.cl, target, s.leaves);
        s.st = St::Modifying, s.want = target;
        ++st_.modifies;
    }
}

void MmStrategy::on_ack(ClientOrderId cl, OrderId, OrderSink&) {
    Slot* s = by_cl(cl);
    if (!s) return;
    if (s->st == St::Pending) s->st = St::Live;
    else if (s->st == St::Modifying) s->st = St::Live, s->px = s->want;
}

void MmStrategy::on_reject(ClientOrderId cl, exchange::Reject why, OrderSink&) {
    Slot* s = by_cl(cl);
    // UnknownOrder: our cancel / modify raced a fill and arrived after the order was gone.
    if (why == exchange::Reject::PostOnlyWouldCross) ++st_.post_only_rejects;
    else if (why == exchange::Reject::UnknownOrder) ++st_.unknown_order_rejects;
    else ++st_.other_rejects;
    if (!s) return;
    if (s->st == St::Modifying) s->st = St::Live;  // the exchange left the order untouched
    else *s = Slot{};
}

void MmStrategy::on_cancel(ClientOrderId cl, OrderSink&) {
    if (Slot* s = by_cl(cl)) *s = Slot{};
}

void MmStrategy::on_fill(const backtest::FillReport& f, OrderSink& out) {
    advance(out.now());
    const double sign = f.side == Side::Buy ? 1.0 : -1.0;
    pos_ += f.side == Side::Buy ? f.qty : -f.qty;
    st_.max_abs_q = std::max<Qty>(st_.max_abs_q, std::llabs(pos_));
    ++st_.fills, st_.lots += f.qty;
    fills_.push_back({out.now(), static_cast<double>(f.px), sign});
    if (Slot* s = by_cl(f.cl_id)) {
        s->leaves -= f.qty;
        if (f.order_done) *s = Slot{};
    }
}

void MmStrategy::on_end(OrderSink& out) {
    advance(out.now());
    if (span_ > 0) {
        st_.mean_q = area_ / span_, st_.mean_abs_q = area_abs_ / span_;
        st_.sd_q = std::sqrt(std::fmax(0.0, area2_ / span_ - st_.mean_q * st_.mean_q));
    }
    if (st_.markout_1s_n > 0) st_.markout_1s = mo1_sum_ / static_cast<double>(st_.markout_1s_n);
    if (st_.markout_10s_n > 0) st_.markout_10s = mo10_sum_ / static_cast<double>(st_.markout_10s_n);
    st_.sigma_final = vol_.sigma();
}

std::unique_ptr<backtest::Strategy> make_mm_strategy(const MmConfig& c, SymbolId s) { return std::make_unique<MmStrategy>(c, s); }

}  // namespace meridian::mm
