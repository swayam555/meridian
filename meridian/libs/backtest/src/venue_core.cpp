#include "venue_core.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"

namespace meridian::backtest::detail {

void BookSnapshot::capture(const exchange::BookView& b, int levels) {
    const auto n = static_cast<std::size_t>(std::clamp(levels, 1, kMaxSnapLevels));
    n_[0] = b.depth(Side::Buy, std::span<exchange::Level>(lv_[0].data(), n));
    n_[1] = b.depth(Side::Sell, std::span<exchange::Level>(lv_[1].data(), n));
    last_ = b.last_trade_px();
    phase_ = b.phase();
}

void BookSnapshot::assign(std::span<const exchange::Level> bids, std::span<const exchange::Level> asks, Px last,
                          exchange::Phase ph) {
    n_[0] = static_cast<int>(std::min<std::size_t>(bids.size(), kMaxSnapLevels));
    n_[1] = static_cast<int>(std::min<std::size_t>(asks.size(), kMaxSnapLevels));
    std::copy_n(bids.begin(), n_[0], lv_[0].begin());
    std::copy_n(asks.begin(), n_[1], lv_[1].begin());
    last_ = last;
    phase_ = ph;
}

Qty BookSnapshot::qty_at(Side s, Px p) const {
    const int i = s == Side::Buy ? 0 : 1;
    for (int k = 0; k < n_[i]; ++k)
        if (lv_[i][static_cast<std::size_t>(k)].px == p) return lv_[i][static_cast<std::size_t>(k)].qty;
    return 0;
}

int BookSnapshot::depth(Side s, std::span<exchange::Level> out) const {
    const int i = s == Side::Buy ? 0 : 1;
    const int n = static_cast<int>(std::min<std::size_t>(out.size(), static_cast<std::size_t>(n_[i])));
    std::copy_n(lv_[i].begin(), n, out.begin());
    return n;
}

Core::Core(const RunConfig& cfg, Strategy& s, LatencyModel& lat, Ts end)
    : cfg_(cfg), strat_(s), lat_(lat), end_(end),
      lat_rng_(core::make_stream(cfg.seed, 0, core::RngPurpose::Latency)) {
    if (cfg.equity_sample_ns < 1) throw std::invalid_argument("backtest: equity_sample_ns must be >= 1");
    if (cfg.snapshot_levels < 1 || cfg.snapshot_levels > kMaxSnapLevels)
        throw std::invalid_argument("backtest: snapshot_levels must be in 1..16");
    md_floor_ = std::max<Ts>(1, lat.min_market_data());
    ack_floor_ = std::max<Ts>(1, lat.min_ack());
    window_cap_ = std::min(md_floor_, ack_floor_);
}

void Core::push_q(QEvent e) {
    e.seq = seq_++;
    q_.push(e);
}

Ts Core::next_q_ts() const { return q_.empty() ? kNoTime : q_.top().ts; }

// Delay from the exchange time `ts` to the strategy, never below the model's declared floor, and never earlier than
// the previous message of the same channel (a feed does not reorder).
Ts Core::feedback_time(Ts ts, Ts floor, Ts draw, Ts& last) {
    const Ts at = std::max(ts + std::max(draw, floor), last);
    last = at;
    return at;
}

void Core::begin(Ts start) {
    now_ = start;
    begun_ = true;
    last_arrival_ = last_md_ = last_resp_ = start;
    next_sample_ = start;
    strat_.on_start(*this);
    QEvent s;
    s.ts = start, s.kind = QKind::Sample;
    push_q(s);
}

ClientOrderId Core::send(const exchange::NewOrder& n) {
    own_.push_back(Own{n.sym, 0});
    const auto cl = static_cast<ClientOrderId>(own_.size());
    Outbound o;
    o.kind = Outbound::Kind::New;
    o.n = n;
    o.n.owner = cfg_.strategy_owner;
    o.n.cl_id = cl;
    o.cl = cl;
    o.sym = n.sym;
    ++res_.orders_sent;
    push_outbound(std::move(o));
    return cl;
}

void Core::cancel(ClientOrderId cl) {
    if (!known_cl(cl)) return;
    Outbound o;
    o.kind = Outbound::Kind::Cancel;
    o.cl = cl, o.sym = own_[cl - 1].sym;
    ++res_.cancels;
    push_outbound(std::move(o));
}

void Core::modify(ClientOrderId cl, Px px, Qty qty) {
    if (!known_cl(cl)) return;
    Outbound o;
    o.kind = Outbound::Kind::Modify;
    o.cl = cl, o.sym = own_[cl - 1].sym, o.px = px, o.qty = qty;
    push_outbound(std::move(o));
}

void Core::push_outbound(Outbound&& o) {
    const Ts at = std::max(now_ + std::max<Ts>(1, lat_.order_entry(lat_rng_)), last_arrival_);
    last_arrival_ = at;
    out_.push_back(std::move(o));
    QEvent e;
    e.ts = at, e.kind = QKind::Arrive;
    push_q(e);
}

void Core::set_timer(Ts at, std::uint64_t tag) {
    QEvent e;
    e.ts = std::max(at, now_ + 1), e.kind = QKind::Timer, e.tag = tag;
    push_q(e);
}

void Core::md_publish(Ts ts, SymbolId sym, const BookSnapshot* snap, std::vector<exchange::Trade>&& trades) {
    MdItem m;
    m.sym = sym;
    m.book = snap != nullptr;
    if (snap) m.snap = *snap;
    m.trades = std::move(trades);
    md_.push_back(std::move(m));
    QEvent e;
    e.ts = feedback_time(ts, md_floor_, lat_.market_data(lat_rng_), last_md_), e.kind = QKind::Md;
    push_q(e);
}

void Core::bind_order(ClientOrderId cl, OrderId id) {
    if (!known_cl(cl)) return;
    own_[cl - 1].id = id;
    id_to_cl_[id] = cl;
}
ClientOrderId Core::cl_of(OrderId id) const {
    const auto it = id_to_cl_.find(id);
    return it == id_to_cl_.end() ? 0 : it->second;
}
OrderId Core::id_of(ClientOrderId cl) const { return known_cl(cl) ? own_[cl - 1].id : 0; }
SymbolId Core::sym_of(ClientOrderId cl) const { return known_cl(cl) ? own_[cl - 1].sym : 0; }

void Core::respond_ack(Ts ts, SymbolId sym, ClientOrderId cl, OrderId id) {
    QEvent e;
    e.ts = feedback_time(ts, ack_floor_, lat_.ack(lat_rng_), last_resp_), e.kind = QKind::Ack;
    e.sym = sym, e.cl = cl, e.id = id;
    push_q(e);
}
void Core::respond_reject(Ts ts, SymbolId sym, ClientOrderId cl, exchange::Reject r) {
    ++res_.rejects;
    QEvent e;
    e.ts = feedback_time(ts, ack_floor_, lat_.ack(lat_rng_), last_resp_), e.kind = QKind::Reject;
    e.sym = sym, e.cl = cl, e.rej = r;
    push_q(e);
}
void Core::respond_cancel(Ts ts, SymbolId sym, ClientOrderId cl, OrderId id) {
    QEvent e;
    e.ts = feedback_time(ts, ack_floor_, lat_.ack(lat_rng_), last_resp_), e.kind = QKind::Cancelled;
    e.sym = sym, e.cl = cl, e.id = id;
    push_q(e);
}

void Core::fill(Ts ts, SymbolId sym, ClientOrderId cl, OrderId id, Side side, Px px, Qty qty, bool maker, bool done) {
    FillReport f;
    f.cl_id = cl, f.px = px, f.qty = qty, f.side = side, f.maker = maker;
    f.fee = fee_micro(cfg_.fees, px, qty, maker);
    f.ts = ts, f.order_done = done;
    ledger_.on_fill(sym, side, px, qty, f.fee);
    res_.fills.push_back(f);
    res_.max_abs_position = std::max<Qty>(res_.max_abs_position, std::llabs(ledger_.position(sym)));
    QEvent e;
    e.ts = feedback_time(ts, ack_floor_, lat_.ack(lat_rng_), last_resp_), e.kind = QKind::Fill;
    e.sym = sym, e.cl = cl, e.id = id, e.fill = f;
    push_q(e);
}

void Core::take_sample(Ts t) {
    const double eq = ledger_.equity([this](SymbolId s) { return mark(s); });
    res_.equity.emplace_back(t, eq);
    last_sample_ts_ = t;
}

void Core::process_q(Ts limit, bool inclusive) {
    while (!q_.empty() && (inclusive ? q_.top().ts <= limit : q_.top().ts < limit)) {
        const QEvent e = q_.top();
        q_.pop();
        now_ = e.ts;
        switch (e.kind) {
            case QKind::Md: {
                MdItem m = std::move(md_.front());
                md_.pop_front();
                for (const exchange::Trade& t : m.trades) strat_.on_trade(t, *this);
                if (m.book) strat_.on_book_for(m.sym, m.snap.view(), *this);
                break;
            }
            case QKind::Ack: strat_.on_ack(e.cl, e.id, *this); break;
            case QKind::Reject: strat_.on_reject(e.cl, e.rej, *this); break;
            case QKind::Cancelled: strat_.on_cancel(e.cl, *this); break;
            case QKind::Fill: strat_.on_fill(e.fill, *this); break;
            case QKind::Timer: strat_.on_timer(e.tag, *this); break;
            case QKind::Arrive: {
                const Outbound o = std::move(out_.front());
                out_.pop_front();
                on_arrival(o);
                break;
            }
            case QKind::Sample: {
                take_sample(e.ts);
                next_sample_ = e.ts + cfg_.equity_sample_ns;
                if (next_sample_ <= end_) {
                    QEvent n;
                    n.ts = next_sample_, n.kind = QKind::Sample;
                    push_q(n);
                }
                break;
            }
        }
    }
}

BacktestResult Core::finish(std::uint64_t market_hash) {
    now_ = end_;
    if (last_sample_ts_ != end_) take_sample(end_);
    strat_.on_end(*this);
    res_.final_pnl = res_.equity.empty() ? 0.0 : res_.equity.back().second;
    core::StateHasher h;
    h.u64(market_hash);
    h.u64(ledger_.state_hash());
    for (const auto& [t, e] : res_.equity) {
        h.i64(t);
        h.f64(e);
    }
    for (const FillReport& f : res_.fills) {
        h.u64(f.cl_id), h.i64(f.px), h.i64(f.qty), h.u32(static_cast<std::uint32_t>(f.side)), h.u32(f.maker);
        h.i64(f.fee), h.i64(f.ts), h.u32(f.order_done);
    }
    h.i64(res_.orders_sent), h.i64(res_.cancels), h.i64(res_.rejects), h.i64(res_.max_abs_position);
    h.f64(res_.final_pnl);
    res_.hash = h.digest();
    return std::move(res_);
}

}  // namespace meridian::backtest::detail
