#include "meridian/mm/estimators.hpp"

#include <cmath>
#include <stdexcept>

#include <qc/stats.hpp>

#include "meridian/exchange/book_view.hpp"

namespace meridian::mm {

// ---------------------------------------------------------------- EwmaVol
EwmaVol::EwmaVol(double halflife_s, double sigma0, double prior_s) {
    if (!(halflife_s > 0.0) || !(sigma0 > 0.0) || !(prior_s > 0.0))
        throw std::invalid_argument("EwmaVol: halflife, sigma0 and prior must be > 0");
    decay_per_s_ = std::log(2.0) / halflife_s;
    num_ = sigma0 * sigma0 * prior_s;
    den_ = prior_s;
}

void EwmaVol::update(Ts ts_ns, double mid) {
    if (!started_) {
        started_ = true, last_ts_ = ts_ns, last_mid_ = mid;
        return;
    }
    if (ts_ns < last_ts_) return;
    const double dt = static_cast<double>(ts_ns - last_ts_) * 1e-9, d = std::exp(-decay_per_s_ * dt), dm = mid - last_mid_;
    num_ = num_ * d + dm * dm;
    den_ = den_ * d + dt;
    last_ts_ = ts_ns, last_mid_ = mid;
}

double EwmaVol::variance() const { return num_ / den_; }
double EwmaVol::sigma() const { return std::sqrt(variance()); }

// ---------------------------------------------------------------- intensity fits
IntensityFit fit_intensity(const std::vector<double>& depth, const std::vector<double>& rate) {
    if (depth.size() != rate.size()) throw std::invalid_argument("fit_intensity: size mismatch");
    std::vector<double> x, y;
    for (std::size_t i = 0; i < depth.size(); ++i)
        if (rate[i] > 0.0 && std::isfinite(rate[i]) && std::isfinite(depth[i])) x.push_back(depth[i]), y.push_back(std::log(rate[i]));
    if (x.size() < 3) throw std::invalid_argument("fit_intensity: need at least 3 points with a positive rate");
    const qc::OlsResult r = qc::ols(x, y);  // throws if depth has no variation
    return {std::exp(r.intercept), -r.slope, r.se_slope, r.n};
}

IntensityFit fit_intensity_counts(const std::vector<double>& depth, const std::vector<double>& fills, const std::vector<double>& exposure) {
    if (depth.size() != fills.size() || depth.size() != exposure.size()) throw std::invalid_argument("fit_intensity_counts: size mismatch");
    double sw = 0, sx = 0, sy = 0;
    std::int64_t n = 0;
    std::vector<double> x, y, w;
    for (std::size_t i = 0; i < depth.size(); ++i) {
        if (!(fills[i] >= 1.0) || !(exposure[i] > 0.0)) continue;
        x.push_back(depth[i]), y.push_back(std::log(fills[i] / exposure[i])), w.push_back(fills[i]);
        sw += fills[i], sx += fills[i] * depth[i], sy += fills[i] * std::log(fills[i] / exposure[i]);
        ++n;
    }
    if (n < 3) throw std::invalid_argument("fit_intensity_counts: need at least 3 depths with a fill");
    const double xb = sx / sw, yb = sy / sw;
    double sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < x.size(); ++i) sxx += w[i] * (x[i] - xb) * (x[i] - xb), sxy += w[i] * (x[i] - xb) * (y[i] - yb);
    if (!(sxx > 0.0)) throw std::invalid_argument("fit_intensity_counts: no variation in depth");
    const double slope = sxy / sxx;
    return {std::exp(yb - slope * xb), -slope, 1.0 / std::sqrt(sxx), n};
}

IntensityFit fit_probe_buckets(const std::vector<ProbeBucket>& pooled) {
    std::vector<double> d, f, e;
    for (const ProbeBucket& b : pooled) {
        if (b.orders <= 0.0 || b.fills < 5.0) continue;
        d.push_back(b.depth_sum / b.orders), f.push_back(b.fills), e.push_back(b.exposure_s);
    }
    return fit_intensity_counts(d, f, e);  // exposure sums both sides, so the rate is per resting order per second
}

// ---------------------------------------------------------------- DepthProbe
DepthProbe::DepthProbe(const ProbeConfig& c, SymbolId sym) : cfg_(c), sym_(sym) {
    if (c.max_depth < 1 || c.size < 1 || c.dwell_ns < 1'000'000) throw std::invalid_argument("DepthProbe: bad config");
    buckets_.assign(static_cast<std::size_t>(c.max_depth), ProbeBucket{});
}

DepthProbe::Probe* DepthProbe::find(ClientOrderId cl) {
    int seen = 0;
    for (auto it = probes_.rbegin(); it != probes_.rend() && seen < 16; ++it, ++seen)
        if (it->cl == cl) return &*it;
    return nullptr;
}

void DepthProbe::on_start(backtest::OrderSink& out) { out.set_timer(out.now() + cfg_.dwell_ns, 0); }

void DepthProbe::on_book_for(SymbolId sym, const exchange::BookView& b, backtest::OrderSink&) {
    if (sym != sym_ || b.best_bid() == kNoPx || b.best_ask() == kNoPx) return;
    mid_ = 0.5 * static_cast<double>(b.best_bid() + b.best_ask());
    have_mid_ = true;
}

void DepthProbe::close_all(Ts now, backtest::OrderSink* out) {
    for (Probe& p : probes_) {
        if (!p.live) continue;
        if (p.acked >= 0) buckets_[static_cast<std::size_t>(p.bucket)].exposure_s += std::fmax(0.0, static_cast<double>(now - p.acked) * 1e-9);
        if (out) out->cancel(p.cl);
        p.live = false;
    }
}

void DepthProbe::on_timer(std::uint64_t, backtest::OrderSink& out) {
    const Ts now = out.now();
    close_all(now, &out);
    if (probes_.size() > 64) probes_.erase(probes_.begin(), probes_.end() - 8);
    if (have_mid_) {
        const int d = next_depth_;
        next_depth_ = d % cfg_.max_depth + 1;
        for (const Side s : {Side::Buy, Side::Sell}) {
            exchange::NewOrder n;
            n.sym = sym_, n.side = s, n.qty = cfg_.size, n.flags = exchange::kPostOnly;
            const double px = s == Side::Buy ? std::ceil(mid_ - d) : std::floor(mid_ + d);
            n.px = static_cast<Px>(px);
            Probe p;
            p.depth = s == Side::Buy ? mid_ - px : px - mid_;
            p.bucket = d - 1, p.live = true;
            p.cl = out.send(n);
            probes_.push_back(p);
        }
    }
    out.set_timer(now + cfg_.dwell_ns, 0);
}

void DepthProbe::on_ack(ClientOrderId cl, OrderId, backtest::OrderSink& out) {
    Probe* p = find(cl);
    if (!p || p->acked >= 0) return;
    p->acked = out.now();
    ProbeBucket& b = buckets_[static_cast<std::size_t>(p->bucket)];
    b.orders += 1.0, b.depth_sum += p->depth;
}

void DepthProbe::on_reject(ClientOrderId cl, exchange::Reject, backtest::OrderSink&) {
    if (Probe* p = find(cl)) p->live = false;
}
void DepthProbe::on_cancel(ClientOrderId, backtest::OrderSink&) {}

void DepthProbe::on_fill(const backtest::FillReport& f, backtest::OrderSink&) {
    Probe* p = find(f.cl_id);
    if (!p) return;
    ProbeBucket& b = buckets_[static_cast<std::size_t>(p->bucket)];
    b.fills += 1.0;
    if (p->live && f.order_done) {
        if (p->acked >= 0) b.exposure_s += std::fmax(0.0, static_cast<double>(f.ts - p->acked) * 1e-9);
        p->live = false;
    }
}

void DepthProbe::on_end(backtest::OrderSink& out) { close_all(out.now(), nullptr); }

}  // namespace meridian::mm
