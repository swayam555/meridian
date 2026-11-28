// OFI accumulation and regression.
#include <stdexcept>

#include <qc/stats.hpp>

#include "meridian/flow/ofi.hpp"

namespace meridian::flow {

OfiAccumulator::OfiAccumulator(SymbolId sym, const exchange::Engine& e, Ts bucket)
    : sym_(sym), engine_(e), bucket_(bucket) {
    if (bucket < 1) throw std::invalid_argument("OfiAccumulator: bucket must be >= 1 ns");
}

void OfiAccumulator::close_bucket() {
    OfiSample s;
    s.t0 = k_ * bucket_, s.t1 = (k_ + 1) * bucket_;
    s.ofi = ofi_;
    s.dmid_ticks = prev_.mid() - mid_start_;
    s.depth = n_obs_ > 0 ? depth_sum_ / static_cast<double>(n_obs_) : 0.5 * static_cast<double>(prev_.bq + prev_.aq);
    done_.push_back(s);
    ++k_;
    mid_start_ = prev_.mid();
    ofi_ = depth_sum_ = 0.0;
    n_obs_ = 0;
}

void OfiAccumulator::on_command_end(Ts ts) {
    const exchange::BookView b = engine_.book(sym_);
    Top t;
    t.bid = b.best_bid(), t.ask = b.best_ask();
    if (t.bid == kNoPx || t.ask == kNoPx) return;
    t.bq = b.bid_qty_at(t.bid), t.aq = b.ask_qty_at(t.ask);
    if (!ready_) {
        // The first, partial bucket starts at the first two-sided quote.
        ready_ = true;
        prev_ = t;
        k_ = ts / bucket_;
        mid_start_ = t.mid();
        return;
    }
    while (ts / bucket_ > k_) close_bucket();
    double e = 0.0;
    if (t.bid >= prev_.bid) e += static_cast<double>(t.bq);
    if (t.bid <= prev_.bid) e -= static_cast<double>(prev_.bq);
    if (t.ask <= prev_.ask) e -= static_cast<double>(t.aq);
    if (t.ask >= prev_.ask) e += static_cast<double>(prev_.aq);
    ofi_ += e;
    depth_sum_ += 0.5 * static_cast<double>(t.bq + t.aq);
    ++n_obs_;
    prev_ = t;
}

OfiRegression ofi_regress(const std::vector<OfiSample>& s) {
    OfiRegression r;
    r.n = static_cast<std::int64_t>(s.size());
    std::vector<double> x, y;
    x.reserve(s.size()), y.reserve(s.size());
    bool varies = false;
    for (const OfiSample& v : s) {
        x.push_back(v.ofi), y.push_back(v.dmid_ticks);
        varies = varies || v.ofi != s.front().ofi;
    }
    if (s.size() < 3 || !varies) return r;
    const qc::OlsResult o = qc::ols(x, y);
    r.beta = o.slope, r.se = o.se_slope, r.r2 = o.r2;
    return r;
}

}  // namespace meridian::flow
