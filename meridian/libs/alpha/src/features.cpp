#include "meridian/alpha/features.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <stdexcept>

namespace meridian::alpha {

FeatureBuilder::FeatureBuilder(Ts bucket) : bucket_(bucket) {
    if (bucket < 1) throw std::invalid_argument("FeatureBuilder: bucket must be >= 1 ns");
}

void FeatureBuilder::emit(std::int64_t k) {
    FeatureRow r;
    const double bq = static_cast<double>(last_.bid_qty), aq = static_cast<double>(last_.ask_qty);
    const double mid = 0.5 * (static_cast<double>(last_.bid) + static_cast<double>(last_.ask));
    const double sp = static_cast<double>(last_.ask - last_.bid);
    r.ofi = ofi_;
    r.imb = bq + aq > 0 ? (bq - aq) / (bq + aq) : 0.0;
    r.spread = sp;
    r.microprice_dev = bq + aq > 0 ? (bq * static_cast<double>(last_.ask) + aq * static_cast<double>(last_.bid)) / (bq + aq) - mid : 0.0;
    const std::size_t n = rows_.size();
    r.ret_1 = n == 0 ? 0.0 : mid - mid_[n - 1];
    r.ret_10 = n == 0 ? 0.0 : mid - mid_[n >= 10 ? n - 10 : 0];
    double ss = r.ret_1 * r.ret_1;
    int cnt = 1;
    for (std::size_t i = n; i > 0 && cnt < 10; --i, ++cnt) ss += rows_[i - 1].ret_1 * rows_[i - 1].ret_1;
    r.vol_10 = std::sqrt(ss / cnt);
    rows_.push_back(r);
    mid_.push_back(mid);
    end_ts_.push_back((k + 1) * bucket_);
    ofi_ = 0.0;
}

int FeatureBuilder::observe(const Quote& q) {
    if (q.bid == kNoPx || q.ask == kNoPx || q.bid_qty <= 0 || q.ask_qty <= 0) return 0;
    const std::int64_t k = q.ts / bucket_;
    int done = 0;
    if (!started_) {
        started_ = open_ = true;
        cur_ = k;
    } else {
        for (; cur_ < k; ++cur_, ++done) emit(cur_);  // the open bucket, then the empty ones before k
        open_ = true;
        // CKS order flow imbalance of this observation against the previous one.
        const double bq = static_cast<double>(q.bid_qty), aq = static_cast<double>(q.ask_qty);
        const double pbq = static_cast<double>(last_.bid_qty), paq = static_cast<double>(last_.ask_qty);
        double e = 0.0;
        if (q.bid >= last_.bid) e += bq;
        if (q.bid <= last_.bid) e -= pbq;
        if (q.ask <= last_.ask) e -= aq;
        if (q.ask >= last_.ask) e += paq;
        ofi_ += e;
    }
    last_ = q;
    return done;
}

int FeatureBuilder::finish() {
    if (!started_ || !open_) return 0;
    emit(cur_);
    ++cur_;
    open_ = false;
    return 1;
}

namespace {
// A simplified L2 book kept from events. A taker is held "pending" until its matching is over, then its remainder rests.
class EventBook {
  public:
    EventBook(SymbolId sym, FeatureBuilder& fb) : sym_(sym), fb_(fb) {}

    void process(const exchange::Event& e) {
        using K = exchange::Event::Kind;
        const SymbolId es = e.kind == K::Trade ? e.trade.sym : e.sym;
        if (es != sym_) return;
        if (pending_ != 0 && !part_of_matching(e)) flush();
        switch (e.kind) {
            case K::Accepted:
                if (e.leaves <= 0) return;  // a stop waiting for its trigger: not in the book
                orders_[e.id] = Ord{e.side, e.px, e.leaves, false};
                pending_ = e.id, pend_ts_ = e.ts;
                return;
            case K::Trade: on_trade(e.trade); return;
            case K::Cancelled:
                if (e.id == pending_) {  // still matching, so this is its remainder (a user cancel was flushed above)
                    orders_.erase(e.id);
                    return;  // the remainder of an IOC / market order never rests; flushed at the command boundary
                }
                remove_resting(e.id);
                orders_.erase(e.id);
                observe(e.ts);
                return;
            case K::Replaced: {
                remove_resting(e.id);
                const auto it = orders_.find(e.id);
                if (it == orders_.end()) return;
                it->second.px = e.px, it->second.leaves = e.leaves;
                pending_ = e.id, pend_ts_ = e.ts;
                return;
            }
            default: return;
        }
    }
    void flush() {
        if (pending_ == 0) return;
        const OrderId id = pending_;
        pending_ = 0;
        const auto it = orders_.find(id);
        if (it != orders_.end()) {
            Ord& o = it->second;
            if (o.px != kNoPx && o.leaves > 0) {
                book(o.side)[o.px] += o.leaves;
                o.resting = true;
            } else {
                orders_.erase(it);
            }
        }
        observe(pend_ts_);
    }

  private:
    struct Ord {
        Side side;
        Px px;
        Qty leaves;
        bool resting;
    };
    bool part_of_matching(const exchange::Event& e) const {
        using K = exchange::Event::Kind;
        if (e.kind == K::Trade) return !e.trade.auction && e.trade.taker == pending_;
        // A user cancel (or expiry) is a later command even when it is the very next event: the order rested first.
        using R = exchange::CancelReason;
        if (e.kind == K::Cancelled) return e.id == pending_ && e.cancel != R::User && e.cancel != R::Expired;
        return false;
    }
    std::map<Px, Qty>& book(Side s) { return s == Side::Buy ? bids_ : asks_; }
    void reduce(Side s, Px px, Qty q) {
        auto& b = book(s);
        const auto it = b.find(px);
        if (it == b.end()) return;
        it->second -= q;
        if (it->second <= 0) b.erase(it);
    }
    void remove_resting(OrderId id) {
        const auto it = orders_.find(id);
        if (it != orders_.end() && it->second.resting) {
            reduce(it->second.side, it->second.px, it->second.leaves);
            it->second.resting = false;
        }
    }
    void on_trade(const exchange::Trade& t) {
        if (t.auction) return;
        if (const auto m = orders_.find(t.maker); m != orders_.end()) {
            if (m->second.resting) reduce(m->second.side, m->second.px, t.qty);
            m->second.leaves -= t.qty;
            if (t.maker_done || m->second.leaves <= 0) orders_.erase(m);
        }
        if (const auto k = orders_.find(t.taker); k != orders_.end()) {
            k->second.leaves -= t.qty;
            if (t.taker_done && k->second.leaves <= 0 && !k->second.resting && t.taker != pending_) orders_.erase(k);
        }
    }
    void observe(Ts ts) {
        if (bids_.empty() || asks_.empty()) return;
        const auto b = bids_.rbegin();
        const auto a = asks_.begin();
        fb_.observe(Quote{ts, b->first, a->first, b->second, a->second});
    }

    SymbolId sym_;
    FeatureBuilder& fb_;
    std::map<Px, Qty> bids_, asks_;
    std::map<OrderId, Ord> orders_;
    OrderId pending_ = 0;
    Ts pend_ts_ = 0;
};
}  // namespace

FeatureSet build_feature_set(const std::vector<exchange::Event>& events, const exchange::SymbolSpec& spec, Ts bucket) {
    FeatureBuilder fb(bucket);
    EventBook book(spec.id, fb);
    for (const auto& e : events) book.process(e);
    book.flush();
    fb.finish();
    return FeatureSet{fb.rows(), fb.end_ts(), fb.mid_end()};
}

std::vector<FeatureRow> build_features(const std::vector<exchange::Event>& events, const exchange::SymbolSpec& spec,
                                       Ts bucket) {
    return build_feature_set(events, spec, bucket).rows;
}

}  // namespace meridian::alpha
