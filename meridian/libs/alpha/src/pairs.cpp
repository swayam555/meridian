#include "meridian/alpha/pairs.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <qc/stats.hpp>

namespace meridian::alpha {
namespace {
constexpr std::uint64_t kSampleTag = 1;
double mid_of(const exchange::BookView& b, bool& ok) {
    const Px bid = b.best_bid(), ask = b.best_ask();
    ok = bid != kNoPx && ask != kNoPx;
    return ok ? 0.5 * (static_cast<double>(bid) + static_cast<double>(ask)) : 0.0;
}
}  // namespace

PairsStrategy::PairsStrategy(const PairsConfig& c) : cfg_(c) {
    if (c.y == c.x || c.unit < 1 || c.warmup < 10 || c.sample_ns < 1 || !(c.entry_z > c.exit_z) || !(c.exit_z >= 0.0) ||
        !(c.stop_z > c.entry_z) || !(c.kalman_delta >= 0.0 && c.kalman_delta < 1.0))
        throw std::invalid_argument("PairsStrategy: bad config");
}

void PairsStrategy::on_start(backtest::OrderSink& out) { out.set_timer(out.now() + cfg_.sample_ns, kSampleTag); }

void PairsStrategy::on_book_for(SymbolId s, const exchange::BookView& b, backtest::OrderSink&) {
    bool ok = false;
    const double m = mid_of(b, ok);
    if (!ok) return;
    if (s == cfg_.y) mid_y_ = m, have_y_ = true;
    if (s == cfg_.x) mid_x_ = m, have_x_ = true;
}

void PairsStrategy::on_fill(const backtest::FillReport& f, backtest::OrderSink&) {
    const auto it = sym_of_.find(f.cl_id);
    if (it != sym_of_.end()) {
        const Qty signed_qty = f.side == Side::Buy ? f.qty : -f.qty;
        (it->second == cfg_.y ? pos_y_ : pos_x_) += signed_qty;
        cash_ -= signed_qty * f.px;
    }
    fees_micro_ += f.fee, ++fills_seen_, lots_traded_ += f.qty;
    if (f.order_done) live_.erase(f.cl_id);
}
void PairsStrategy::on_reject(ClientOrderId cl, exchange::Reject, backtest::OrderSink&) { live_.erase(cl); }
void PairsStrategy::on_cancel(ClientOrderId cl, backtest::OrderSink&) { live_.erase(cl); }

void PairsStrategy::on_timer(std::uint64_t tag, backtest::OrderSink& out) {
    if (tag != kSampleTag) return;
    out.set_timer(out.now() + cfg_.sample_ns, kSampleTag);
    sample(out);
}

void PairsStrategy::init_filter() {
    y_ref_ = x_ref_ = 0.0;
    for (std::size_t i = 0; i < wy_.size(); ++i) y_ref_ += wy_[i], x_ref_ += wx_[i];
    y_ref_ /= static_cast<double>(wy_.size()), x_ref_ /= static_cast<double>(wx_.size());
    std::vector<double> xs(wx_.size()), ys(wy_.size());
    for (std::size_t i = 0; i < xs.size(); ++i) xs[i] = wx_[i] - x_ref_, ys[i] = wy_[i] - y_ref_;
    const auto fit = qc::ols(xs, ys);  // throws if the x mid never moved
    const double n = static_cast<double>(xs.size());
    double rss = 0.0;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const double e = ys[i] - fit.intercept - fit.slope * xs[i];
        rss += e * e;
    }
    const double resid_var = std::max(1e-6, rss / (n - 2.0));
    const double ov = cfg_.obs_var > 0.0 ? cfg_.obs_var : resid_var;
    kf_ = std::make_unique<KalmanHedge>(cfg_.kalman_delta, ov);
    kf_->reset(fit.intercept, fit.slope, std::max(1e-12, fit.se_intercept * fit.se_intercept),
               std::max(1e-12, fit.se_slope * fit.se_slope));
}

void PairsStrategy::sample(backtest::OrderSink& out) {
    if (!have_y_ || !have_x_) return;
    ++samples_;
    if (!kf_) {
        wy_.push_back(mid_y_), wx_.push_back(mid_x_);
        if (static_cast<int>(wy_.size()) >= cfg_.warmup) {
            try {
                init_filter();
            } catch (const std::invalid_argument&) {
                wy_.clear(), wx_.clear();  // a flat x so far: collect again
            }
        }
        return;
    }
    kf_->update(mid_y_ - y_ref_, mid_x_ - x_ref_);
    last_z_ = kf_->zscore();
    decide(last_z_, out);
    reconcile(out);
}

void PairsStrategy::decide(double z, backtest::OrderSink& out) {
    const bool closing = cfg_.flatten_at > 0 && out.now() >= cfg_.flatten_at;
    const auto go_flat = [&] { mode_ = Mode::Flat, tgt_y_ = tgt_x_ = 0; };
    if (closing) {
        go_flat();
        return;
    }
    switch (mode_) {
        case Mode::Flat: {
            if (blocked_) {
                if (std::fabs(z) < cfg_.exit_z) blocked_ = false;
                return;
            }
            if (pos_y_ != 0 || pos_x_ != 0 || !live_.empty()) return;  // wait for the last trade to settle
            const Qty hx = std::max<Qty>(1, std::llround(kf_->beta() * static_cast<double>(cfg_.unit)));
            if (z > cfg_.entry_z && z < cfg_.stop_z) {  // y rich: sell y, buy beta x
                mode_ = Mode::ShortSpread, tgt_y_ = -cfg_.unit, tgt_x_ = hx, ++entries_;
            } else if (z < -cfg_.entry_z && z > -cfg_.stop_z) {
                mode_ = Mode::LongSpread, tgt_y_ = cfg_.unit, tgt_x_ = -hx, ++entries_;
            }
            return;
        }
        case Mode::ShortSpread:
            if (z > cfg_.stop_z) go_flat(), blocked_ = true, ++stops_;
            else if (z < cfg_.exit_z) go_flat(), ++round_trips_;
            return;
        case Mode::LongSpread:
            if (z < -cfg_.stop_z) go_flat(), blocked_ = true, ++stops_;
            else if (z > -cfg_.exit_z) go_flat(), ++round_trips_;
            return;
    }
}

// Sends market IOC orders for the gap between the target and the filled position, once nothing is outstanding.
void PairsStrategy::reconcile(backtest::OrderSink& out) {
    if (!live_.empty()) return;
    const std::pair<SymbolId, Qty> legs[2] = {{cfg_.y, tgt_y_ - pos_y_}, {cfg_.x, tgt_x_ - pos_x_}};
    for (const auto& [sym, gap] : legs) {
        if (gap == 0) continue;
        exchange::NewOrder n;
        n.sym = sym, n.side = gap > 0 ? Side::Buy : Side::Sell, n.type = exchange::OrdType::Market;
        n.tif = exchange::Tif::Ioc, n.qty = gap > 0 ? gap : -gap;
        const ClientOrderId cl = out.send(n);
        sym_of_[cl] = sym;
        live_.insert(cl);
    }
}

std::unique_ptr<backtest::Strategy> make_pairs_strategy(const PairsConfig& c) { return std::make_unique<PairsStrategy>(c); }

}  // namespace meridian::alpha
