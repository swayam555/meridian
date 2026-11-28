// ReferenceEngine, the differential oracle: orders, matching, cancel, modify. See reference_impl.hpp.
#include <algorithm>
#include <stdexcept>

#include "meridian/core/hash.hpp"
#include "reference_impl.hpp"

namespace meridian::exchange {

Qty ReferenceEngine::Impl::Sym::qty_at(Side s, Px p) const {
    Qty q = 0;
    for (const ROrder& o : v)
        if (o.st == RState::Book && o.side == s && o.px == p) q += o.vis;
    return q;
}

int ReferenceEngine::Impl::Sym::depth(Side s, std::span<Level> out) const {
    std::map<Px, Level> agg;
    for (const ROrder& o : v) {
        if (o.st != RState::Book || o.side != s) continue;
        Level& l = agg[o.px];
        l.px = o.px, l.qty += o.vis, ++l.orders;
    }
    int n = 0;
    auto put = [&](const Level& l) { if (n < static_cast<int>(out.size())) out[static_cast<std::size_t>(n++)] = l; };
    if (s == Side::Buy) for (auto it = agg.rbegin(); it != agg.rend(); ++it) put(it->second);
    else for (auto& kv : agg) put(kv.second);
    return n;
}

std::int64_t ReferenceEngine::Impl::Sym::queue_ahead(OrderId id) const {
    const int i = find(id);
    if (i < 0 || v[static_cast<std::size_t>(i)].st != RState::Book) return -1;
    const ROrder& me = v[static_cast<std::size_t>(i)];
    std::int64_t a = 0;
    for (const ROrder& o : v)
        if (o.st == RState::Book && o.side == me.side && o.px == me.px && o.qs < me.qs) a += o.vis;
    return a;
}

void ReferenceEngine::Impl::reject(EventSink& s, SymbolId sym, OrderId id, OwnerId ow, ClientOrderId cl, Side sd, Px px,
                                   Qty q, Reject r, Phase ph) {
    Event e;
    e.kind = Event::Kind::Rejected;
    e.sym = sym, e.id = id, e.owner = ow, e.cl_id = cl, e.side = sd, e.px = px, e.qty = q, e.reject = r, e.phase = ph;
    emit(s, e);
}

void ReferenceEngine::Impl::cancel_event(EventSink& s, const ROrder& o, Qty qty, Qty leaves, CancelReason why) {
    Event e = event_for(Event::Kind::Cancelled, o);
    e.qty = qty, e.leaves = leaves, e.cancel = why;
    emit(s, e);
}

// A resting order was just reduced: remove it, or show the next slice at the back of its price.
void ReferenceEngine::Impl::after_fill(Sym& S, OrderId id, EventSink& sink) {
    ROrder& m = S.v[static_cast<std::size_t>(S.find(id))];
    if (m.rem == 0) return S.erase(id);
    if (m.vis > 0) return;
    m.vis = std::min(m.disp, m.rem);
    m.qs = qseq++;
    Event e = event_for(Event::Kind::IcebergRefill, m);
    e.qty = m.vis, e.leaves = m.rem;
    emit(sink, e);
}

// Matches taker t (t.rem is updated) against the resting orders of the other side.
ReferenceEngine::Impl::End ReferenceEngine::Impl::run(Sym& S, ROrder& t, EventSink& sink) {
    const bool market = t.type == OrdType::Market;
    int levels = 0;
    Px cur = kNoPx;
    while (t.rem > 0) {
        const ROrder* top = nullptr;  // best-priority opposing order the taker may trade with (linear scan)
        for (const ROrder& o : S.v)
            if (o.st == RState::Book && o.side != t.side && (market || px_ok(t.side, o.px, t.px)) && (!top || better(o, *top)))
                top = &o;
        if (!top) return End::Dry;
        const ROrder m = *top;  // copy: the vector is modified below
        if (market && m.px != cur) {
            if (++levels > S.spec.max_sweep_levels) return End::Sweep;
            cur = m.px;
        }
        const std::size_t mi = static_cast<std::size_t>(S.find(m.id));
        const bool conflict = t.grp != 0 && t.stp != StpMode::None && m.grp == t.grp;
        if (conflict) {
            if (t.stp == StpMode::CancelNewest) return End::Stp;
            if (t.stp == StpMode::CancelOldest || t.stp == StpMode::CancelBoth) {
                cancel_event(sink, m, m.rem, 0, CancelReason::Stp);
                S.erase(m.id);
                S.changed = true;
                if (t.stp == StpMode::CancelBoth) return End::Stp;
                continue;
            }
            const Qty q = std::min(t.rem, m.vis);
            t.rem -= q;
            S.v[mi].rem -= q;
            S.v[mi].vis -= q;
            cancel_event(sink, m, q, S.v[mi].rem, CancelReason::Stp);
            after_fill(S, m.id, sink);
            cancel_event(sink, t, q, t.rem, CancelReason::Stp);
            continue;
        }
        const Qty q = std::min(t.rem, m.vis);
        t.rem -= q;
        S.v[mi].rem -= q;
        S.v[mi].vis -= q;
        Event e = event_for(Event::Kind::Trade, t);
        e.px = m.px, e.qty = q, e.leaves = t.rem;
        e.trade.match_seq = mseq++, e.trade.sym = t.sym, e.trade.taker = t.id, e.trade.maker = m.id;
        e.trade.taker_owner = t.owner, e.trade.maker_owner = m.owner, e.trade.px = m.px, e.trade.qty = q;
        e.trade.taker_side = t.side, e.trade.maker_done = S.v[mi].rem == 0, e.trade.taker_done = t.rem == 0;
        S.last = m.px;
        S.traded = true;
        emit(sink, e);
        after_fill(S, m.id, sink);
    }
    return End::Done;
}

void ReferenceEngine::Impl::rest(Sym& S, ROrder& t) {
    t.vis = t.disp > 0 ? std::min(t.disp, t.rem) : t.rem;
    t.qs = qseq++;
    t.st = t.type == OrdType::Market ? RState::Mkt : RState::Book;
    S.changed = true;
    S.add(t);
}

// t is not in the book (already removed). In Continuous it matches first; what may rest goes to the back.
void ReferenceEngine::Impl::trade_or_rest(Sym& S, ROrder t, EventSink& sink) {
    if (S.ph == Phase::Continuous) {
        const End end = run(S, t, sink);
        if (t.rem == 0) return;
        CancelReason why;
        if (end == End::Stp) why = CancelReason::Stp;
        else if (end == End::Sweep) why = CancelReason::SweepLimit;
        else if (t.type == OrdType::Market) why = CancelReason::MarketNoLiquidity;
        else if (t.tif == Tif::Ioc || t.tif == Tif::Fok) why = CancelReason::IocRemainder;
        else return rest(S, t);
        return cancel_event(sink, t, t.rem, 0, why);
    }
    rest(S, t);
}

Reject ReferenceEngine::Impl::fok(const Sym& S, const ROrder& t) const {
    const bool market = t.type == OrdType::Market;
    std::vector<ROrder> range;
    for (const ROrder& o : S.v)
        if (o.st == RState::Book && o.side != t.side && (market || px_ok(t.side, o.px, t.px))) range.push_back(o);
    // A limit FOK only needs sums over the range; a market FOK needs priority order to count levels.
    if (market) std::sort(range.begin(), range.end(), better);
    Qty available = 0;
    bool conflicted = false;
    int levels = 0;
    Px cur = kNoPx;
    for (const ROrder& m : range) {
        if (market && m.px != cur) {
            if (++levels > S.spec.max_sweep_levels) break;
            cur = m.px;
        }
        if (t.grp != 0 && t.stp != StpMode::None && m.grp == t.grp) conflicted = true;
        else available += m.rem;  // the reserve of an iceberg is reachable by the same sweep
    }
    if (available < t.rem) return Reject::FokNotFillable;
    return conflicted ? Reject::FokStpConflict : Reject::None;
}

OrderId ReferenceEngine::Impl::new_order(const NewOrder& n, EventSink& sink) {
    auto rej = [&](Reject r) {
        reject(sink, n.sym, 0, n.owner, n.cl_id, n.side, n.px, n.qty, r);
        return OrderId{0};
    };
    const auto it = syms.find(n.sym);
    if (it == syms.end()) return rej(Reject::UnknownSymbol);
    Sym& S = it->second;
    const bool ice = n.display_qty > 0 && n.display_qty < n.qty;
    const bool is_stop = n.type == OrdType::Stop || n.type == OrdType::StopLimit;
    const bool is_peg = n.type == OrdType::Peg;
    const bool is_limit = n.type == OrdType::Limit;
    const bool good_til = n.tif == Tif::Day || n.tif == Tif::Gtc;
    const bool ioc_fok = n.tif == Tif::Ioc || n.tif == Tif::Fok;
    if (static_cast<int>(n.type) > 4 || static_cast<int>(n.tif) > 5 || (is_peg && ice)) return rej(Reject::Unsupported);
    if (S.ph == Phase::Closed || S.ph == Phase::Halted) return rej(Reject::WrongPhase);
    if (in_auction(S.ph) && ioc_fok) return rej(Reject::WrongPhase);
    if (n.tif == Tif::AtOpen && !(S.ph == Phase::PreOpen || S.ph == Phase::OpeningAuction)) return rej(Reject::WrongPhase);
    if (n.tif == Tif::AtClose && !(S.ph == Phase::PreClose || S.ph == Phase::ClosingAuction)) return rej(Reject::WrongPhase);
    const bool post = (n.flags & kPostOnly) != 0;
    if ((n.flags | kPostOnly) != kPostOnly) return rej(Reject::BadTifForType);
    if (post && (!is_limit || ioc_fok)) return rej(Reject::BadTifForType);
    if ((is_stop || is_peg) && !good_til) return rej(Reject::BadTifForType);
    if (ice && (ioc_fok || !(is_limit || n.type == OrdType::StopLimit))) return rej(Reject::BadTifForType);
    if (n.qty <= 0 || n.qty > S.spec.max_order_qty || n.qty % S.spec.lot != 0) return rej(Reject::BadQty);
    if (n.display_qty < 0 || (ice && n.display_qty % S.spec.lot != 0)) return rej(Reject::BadQty);
    std::vector<Px> prices;
    if (is_limit || n.type == OrdType::StopLimit) prices.push_back(n.px);
    if (is_stop) prices.push_back(n.stop_px);
    for (const Px p : prices) {
        if (p == kNoPx) return rej(Reject::BadPx);
        if (p < S.spec.min_px || p > S.spec.max_px) return rej(Reject::PxOutOfRange);
    }
    if (is_peg && (n.peg == PegRef::None || static_cast<int>(n.peg) > 3)) return rej(Reject::BadPx);
    if (is_peg && (n.peg_offset >= (Px{1} << 20) || n.peg_offset <= -(Px{1} << 20))) return rej(Reject::PxOutOfRange);
    const bool needs_slot = in_auction(S.ph) || is_stop || is_peg || (is_limit && !ioc_fok);
    if (needs_slot && live() >= cfg.max_orders) return rej(Reject::PoolExhausted);

    ROrder t;
    t.owner = n.owner, t.cl = n.cl_id, t.sym = n.sym, t.side = n.side, t.type = n.type, t.tif = n.tif;
    t.px = is_limit || n.type == OrdType::StopLimit ? n.px : kNoPx;
    t.rem = t.vis = n.qty, t.grp = n.stp_group, t.stp = n.stp, t.post = post;
    t.disp = ice ? n.display_qty : 0;
    if (is_stop) t.stop_px = n.stop_px;
    if (is_peg) t.peg = n.peg, t.off = n.peg_offset;
    if (post) {
        const Px ob = S.best(opposite(n.side));
        if (ob != kNoPx && px_ok(n.side, ob, n.px)) return rej(Reject::PostOnlyWouldCross);
    }
    if (n.tif == Tif::Fok) {
        const Reject r = fok(S, t);
        if (r != Reject::None) return rej(r);
    }
    if (is_peg) {
        if (S.n_peg == 0) S.peg_bid = S.best(Side::Buy, true), S.peg_ask = S.best(Side::Sell, true);
        t.px = peg_price(S, n.side, n.peg, n.peg_offset);
    }
    t.id = next_id++;
    Event a = event_for(Event::Kind::Accepted, t);
    a.qty = n.qty;
    a.leaves = is_stop || (is_peg && t.px == kNoPx) ? 0 : ice ? n.display_qty : n.qty;
    emit(sink, a);
    if (is_stop) {
        t.st = RState::Stop;
        S.add(t);
    } else if (is_peg && t.px == kNoPx) {
        cancel_event(sink, t, t.rem, 0, CancelReason::MarketNoLiquidity);
    } else {
        trade_or_rest(S, t, sink);
    }
    return t.id;
}

void ReferenceEngine::Impl::cancel(const CancelOrder& c, EventSink& sink) {
    const auto it = syms.find(c.sym);
    if (it == syms.end()) return reject(sink, c.sym, c.id, c.owner, 0, Side::Buy, 0, 0, Reject::UnknownSymbol);
    Sym& S = it->second;
    const int i = S.find(c.id);
    if (i < 0) return reject(sink, c.sym, c.id, c.owner, 0, Side::Buy, 0, 0, Reject::UnknownOrder);
    const ROrder o = S.v[static_cast<std::size_t>(i)];
    if (o.owner != c.owner) return reject(sink, c.sym, c.id, c.owner, o.cl, o.side, o.px, o.rem, Reject::NotOwner);
    cancel_event(sink, o, o.rem, 0, CancelReason::User);
    if (o.st == RState::Book || o.st == RState::Mkt) S.changed = true;
    S.erase(c.id);
}

void ReferenceEngine::Impl::modify(const ModifyOrder& m, EventSink& sink) {
    const auto it = syms.find(m.sym);
    if (it == syms.end())
        return reject(sink, m.sym, m.id, m.owner, 0, Side::Buy, m.new_px, m.new_qty, Reject::UnknownSymbol);
    Sym& S = it->second;
    const int i = S.find(m.id);
    if (i < 0) return reject(sink, m.sym, m.id, m.owner, 0, Side::Buy, m.new_px, m.new_qty, Reject::UnknownOrder);
    ROrder o = S.v[static_cast<std::size_t>(i)];
    auto rej = [&](Reject r) { reject(sink, m.sym, o.id, m.owner, o.cl, o.side, m.new_px, m.new_qty, r); };
    if (o.owner != m.owner) return rej(Reject::NotOwner);
    if (m.new_qty <= 0) {
        CancelOrder c;
        c.sym = m.sym, c.owner = m.owner, c.id = m.id;
        return cancel(c, sink);
    }
    if (S.ph == Phase::Closed || S.ph == Phase::Halted) return rej(Reject::WrongPhase);
    if (o.st == RState::Stop || o.st == RState::Pending) return rej(Reject::Unsupported);
    if (m.new_qty > S.spec.max_order_qty || m.new_qty % S.spec.lot != 0) return rej(Reject::BadQty);
    Px px = o.px;
    if (o.type != OrdType::Market && o.type != OrdType::Peg) {
        if (m.new_px == kNoPx) return rej(Reject::BadPx);
        if (m.new_px < S.spec.min_px || m.new_px > S.spec.max_px) return rej(Reject::PxOutOfRange);
        px = m.new_px;
    }
    const bool shrink = px == o.px && m.new_qty < o.rem;
    if (!shrink && o.post) {
        const Px ob = S.best(opposite(o.side));
        if (ob != kNoPx && px_ok(o.side, ob, px)) return rej(Reject::PostOnlyWouldCross);
    }
    Event rep = event_for(Event::Kind::Replaced, o);
    rep.px = px, rep.qty = m.new_qty;
    ROrder& live_order = S.v[static_cast<std::size_t>(i)];
    if (o.st == RState::Parked) {
        live_order.rem = live_order.vis = m.new_qty;
        rep.leaves = 0;
        return emit(sink, rep);
    }
    if (shrink) {
        live_order.rem = m.new_qty;
        live_order.vis = std::min(live_order.vis, m.new_qty);
        S.changed = true;
        rep.leaves = live_order.vis;
        return emit(sink, rep);
    }
    S.erase(o.id);
    S.changed = true;
    o.px = px, o.rem = o.vis = m.new_qty;
    rep.leaves = o.disp > 0 ? std::min(o.disp, m.new_qty) : m.new_qty;
    emit(sink, rep);
    trade_or_rest(S, o, sink);
}

ReferenceEngine::ReferenceEngine(const EngineConfig& c) : impl_(std::make_unique<Impl>()) { impl_->cfg = c; }
ReferenceEngine::~ReferenceEngine() = default;
ReferenceEngine::ReferenceEngine(ReferenceEngine&&) noexcept = default;
ReferenceEngine& ReferenceEngine::operator=(ReferenceEngine&&) noexcept = default;

void ReferenceEngine::add_symbol(const SymbolSpec& s) {
    if (s.min_px > s.max_px || s.min_px == kNoPx || s.lot < 1 || s.max_order_qty < 1 || s.max_sweep_levels < 1 ||
        s.max_stop_cascade < 1 || static_cast<std::uint64_t>(s.max_px) - static_cast<std::uint64_t>(s.min_px) >= (1ULL << 20) ||
        impl_->syms.count(s.id))
        throw std::invalid_argument("reference: bad SymbolSpec");
    impl_->syms[s.id].spec = s;
}

OrderId ReferenceEngine::submit(const Command& c, EventSink& sink) { return impl_->submit(c, sink); }

BookView ReferenceEngine::book(SymbolId s) const {
    const auto it = impl_->syms.find(s);
    return it == impl_->syms.end() ? BookView() : BookView(&it->second);
}

std::optional<OrderInfo> ReferenceEngine::order(OrderId id) const {
    for (const auto& [sym, S] : impl_->syms) {
        const int i = S.find(id);
        if (i < 0) continue;
        const ROrder& o = S.v[static_cast<std::size_t>(i)];
        const bool resting = o.st == RState::Book || o.st == RState::Mkt;
        return OrderInfo{o.id, o.owner, o.side, o.type, o.px, o.rem, resting ? o.vis : 0, resting ? o.rem - o.vis : 0, resting};
    }
    return std::nullopt;
}

Seq ReferenceEngine::next_seq() const { return impl_->seq; }
std::size_t ReferenceEngine::resting_orders() const { return impl_->live(); }

std::uint64_t ReferenceEngine::state_hash() const {
    core::StateHasher h;
    for (const auto& [id, S] : impl_->syms) {
        h.u32(id);
        auto pick = [&S](RState st, int side, auto less) {
            std::vector<ROrder> v;
            for (const ROrder& o : S.v)
                if (o.st == st && (side < 0 || static_cast<int>(o.side) == side)) v.push_back(o);
            std::sort(v.begin(), v.end(), less);
            return v;
        };
        auto put = [&h](const ROrder& o) {
            h.u64(o.id), h.u32(o.owner), h.i64(o.px), h.i64(o.rem), h.i64(o.vis), h.u64(o.qs);
        };
        auto by_qs = [](const ROrder& a, const ROrder& b) { return a.qs < b.qs; };
        auto by_id = [](const ROrder& a, const ROrder& b) { return a.id < b.id; };
        auto by_fired = [](const ROrder& a, const ROrder& b) { return a.fired < b.fired; };
        for (int sd = 0; sd < 2; ++sd) {
            h.u32(static_cast<std::uint32_t>(sd) | 0x80000000u);
            for (const ROrder& o : pick(RState::Book, sd, better)) put(o);
        }
        for (int sd = 0; sd < 2; ++sd) {
            const auto v = pick(RState::Mkt, sd, by_qs);
            if (!v.empty()) h.u32(0x40000000u | static_cast<std::uint32_t>(sd));
            for (const ROrder& o : v) put(o);
        }
        const auto pend = pick(RState::Pending, -1, by_fired);
        if (!pend.empty()) h.u32(0x20000000u);
        for (const ROrder& o : pend) put(o);
        const auto stops = pick(RState::Stop, -1, by_id);
        if (!stops.empty()) h.u32(0x10000000u);
        for (const ROrder& o : stops) put(o), h.i64(o.stop_px);
        const auto parked = pick(RState::Parked, -1, by_id);
        if (!parked.empty()) h.u32(0x08000000u);
        for (const ROrder& o : parked) put(o);
    }
    return h.digest();
}

}  // namespace meridian::exchange
