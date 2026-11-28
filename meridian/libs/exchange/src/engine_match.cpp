// Engine: new-order validation, the matching loop (price-time, STP, sweep limit), the FOK dry run and the
// disposal of what is left of a taker.
#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

namespace {
bool stp_conflict(const Taker& t, const Order& m) {
    return t.stp_group != 0 && t.stp != StpMode::None && m.stp_group == t.stp_group;
}
Event cancelled_event(SymbolId sym, OrderId id, OwnerId owner, ClientOrderId cl, Side side, Px px, Qty qty, Qty leaves,
                      CancelReason why) {
    Event e;
    e.kind = Event::Kind::Cancelled;
    e.sym = sym, e.id = id, e.owner = owner, e.cl_id = cl, e.side = side, e.px = px;
    e.qty = qty, e.leaves = leaves, e.cancel = why;
    return e;
}
}  // namespace

void Engine::Impl::cancel_taker(SymState& S, Taker& t, CancelReason why, EventSink& sink) {
    Event e = cancelled_event(S.spec.id, t.id, t.owner, t.cl_id, t.side, t.px, t.leaves, 0, why);
    emit(sink, e);
    t.leaves = 0;
}

// Rule 2: sum the matchable quantity over the whole crossing range, excluding STP-conflicting orders. Short of qty =>
// FokNotFillable; otherwise any conflicting order anywhere in the range => FokStpConflict.
Reject Engine::Impl::fok_check(const SymState& S, const Taker& t) const {
    const LadderSide& opp = S.sd[static_cast<int>(opposite(t.side))];
    const bool buy = t.side == Side::Buy;
    const bool mkt = t.type == OrdType::Market;
    Qty need = t.leaves;
    bool conflict = false;
    int levels = 0;
    std::int64_t li = buy ? opp.bm.lowest() : opp.bm.highest();
    while (li >= 0) {
        const std::uint64_t u = static_cast<std::uint64_t>(li);
        if (mkt ? ++levels > S.spec.max_sweep_levels : !crosses(t.side, S.px_of(u), t.px)) break;
        for (std::uint32_t at = opp.lv[u].head; at != kNil; at = pool[at].next) {
            const Order& m = pool[at];
            if (stp_conflict(t, m)) conflict = true;
            else if (need > 0) need -= total(at);  // a sweep can consume an iceberg's reserve through refills
        }
        if (need <= 0 && (conflict || t.stp_group == 0 || t.stp == StpMode::None)) break;  // outcome is decided
        li = buy ? (u + 1 >= S.ticks() ? -1 : opp.bm.next_ge(u + 1)) : (u == 0 ? -1 : opp.bm.prev_le(u - 1));
    }
    if (need > 0) return Reject::FokNotFillable;
    return conflict ? Reject::FokStpConflict : Reject::None;
}

Stop Engine::Impl::match(SymState& S, Taker& t, EventSink& sink) {
    LadderSide& opp = S.sd[static_cast<int>(opposite(t.side))];
    const bool buy = t.side == Side::Buy;
    const bool mkt = t.type == OrdType::Market;
    int levels = 0;
    Px cur = kNoPx;
    while (t.leaves > 0) {
        const std::int64_t li = buy ? opp.bm.lowest() : opp.bm.highest();
        if (li < 0) return Stop::NoLiq;
        const Px lp = S.px_of(static_cast<std::uint64_t>(li));
        if (!mkt) {
            if (!crosses(t.side, lp, t.px)) return Stop::NoCross;
        } else if (lp != cur) {
            if (++levels > S.spec.max_sweep_levels) return Stop::Sweep;
            cur = lp;
        }
        LevelNode& L = opp.lv[static_cast<std::size_t>(li)];
        while (t.leaves > 0 && L.head != kNil) {
            const std::uint32_t mi = L.head;
            Order& m = pool[mi];
            if (stp_conflict(t, m)) {
                if (t.stp == StpMode::CancelNewest) return Stop::Stp;
                if (t.stp == StpMode::CancelOldest || t.stp == StpMode::CancelBoth) {
                    cancel_resting(S, mi, CancelReason::Stp, sink);
                    if (t.stp == StpMode::CancelBoth) return Stop::Stp;
                    continue;
                }
                // Decrement: both sides shrink by min(leaves), no trade; a side that reaches zero is gone.
                const Qty q = std::min(t.leaves, m.leaves);
                t.leaves -= q;
                m.leaves -= q;
                L.qty -= q;
                Event em = cancelled_event(S.spec.id, m.id, m.owner, m.cl_id, m.side, m.px, q, total(mi), CancelReason::Stp);
                emit(sink, em);
                if (m.leaves == 0) slice_done(S, mi, sink);
                Event et = cancelled_event(S.spec.id, t.id, t.owner, t.cl_id, t.side, t.px, q, t.leaves, CancelReason::Stp);
                emit(sink, et);
                continue;
            }
            const Qty q = std::min(t.leaves, m.leaves);
            t.leaves -= q;
            m.leaves -= q;
            L.qty -= q;
            const bool maker_done = total(mi) == 0;
            Event e;
            e.kind = Event::Kind::Trade;
            e.sym = S.spec.id, e.id = t.id, e.owner = t.owner, e.cl_id = t.cl_id, e.side = t.side;
            e.px = m.px, e.qty = q, e.leaves = t.leaves;
            e.trade = Trade{match_seq++, S.spec.id, t.id, m.id, t.owner, m.owner, m.px, q, t.side, maker_done, t.leaves == 0, false};
            S.last_trade = m.px;
            S.traded = true;
            emit(sink, e);
            if (m.leaves == 0) slice_done(S, mi, sink);
        }
    }
    return Stop::NoCross;
}

// Cancels the remainder if the taker may not rest. Returns true if the caller must put it on the book.
bool Engine::Impl::settle(SymState& S, Taker& t, Stop st, EventSink& sink) {
    if (t.leaves == 0) return false;
    if (st == Stop::Stp) cancel_taker(S, t, CancelReason::Stp, sink);
    else if (st == Stop::Sweep) cancel_taker(S, t, CancelReason::SweepLimit, sink);
    else if (t.type == OrdType::Market) cancel_taker(S, t, CancelReason::MarketNoLiquidity, sink);
    else if (t.tif == Tif::Ioc || t.tif == Tif::Fok) cancel_taker(S, t, CancelReason::IocRemainder, sink);
    else return true;
    return false;
}

// Matches (in Continuous) an order that already owns a pool slot and is detached, then rests or destroys it.
void Engine::Impl::run_slot(SymState& S, std::uint32_t idx, Taker& t, EventSink& sink) {
    if (S.ph == Phase::Continuous) {
        const Stop st = match(S, t, sink);
        if (!settle(S, t, st, sink)) return destroy(S, idx);
    } else if (t.type == OrdType::Market) {
        return rest_market(S, idx, t.leaves);
    }
    rest_on_book(S, idx, t.leaves);
}

OrderId Engine::Impl::new_order(const NewOrder& n, EventSink& sink) {
    auto rej = [&](Reject r) {
        reject(sink, n.sym, 0, n.owner, n.cl_id, n.side, n.px, n.qty, r);
        return OrderId{0};
    };
    SymState* Sp = find(n.sym);
    if (!Sp) return rej(Reject::UnknownSymbol);
    SymState& S = *Sp;
    const bool iceberg = n.display_qty > 0 && n.display_qty < n.qty;
    const bool stop = n.type == OrdType::Stop || n.type == OrdType::StopLimit;
    const bool peg = n.type == OrdType::Peg;
    const bool immediate = n.tif == Tif::Ioc || n.tif == Tif::Fok;
    if (n.type > OrdType::Peg || n.tif > Tif::AtClose || (peg && iceberg)) return rej(Reject::Unsupported);

    // Rule 10: which phases take which orders.
    const bool opening = S.ph == Phase::PreOpen || S.ph == Phase::OpeningAuction;
    const bool closing = S.ph == Phase::PreClose || S.ph == Phase::ClosingAuction;
    if (S.ph == Phase::Closed || S.ph == Phase::Halted || (collecting(S.ph) && immediate) ||
        (n.tif == Tif::AtOpen && !opening) || (n.tif == Tif::AtClose && !closing))
        return rej(Reject::WrongPhase);

    const bool post = (n.flags & kPostOnly) != 0;
    if ((n.flags & ~static_cast<std::uint16_t>(kPostOnly)) != 0 || (post && (n.type != OrdType::Limit || immediate)) ||
        ((stop || peg) && n.tif != Tif::Day && n.tif != Tif::Gtc) ||
        (iceberg && (immediate || (n.type != OrdType::Limit && n.type != OrdType::StopLimit))))
        return rej(Reject::BadTifForType);
    if (n.qty <= 0 || n.qty > S.spec.max_order_qty || n.qty % S.spec.lot != 0 || n.display_qty < 0 ||
        (iceberg && n.display_qty % S.spec.lot != 0))
        return rej(Reject::BadQty);
    const bool has_px = n.type == OrdType::Limit || n.type == OrdType::StopLimit;
    auto bad_px = [&](Px p) {
        return p == kNoPx ? Reject::BadPx : p < S.spec.min_px || p > S.spec.max_px ? Reject::PxOutOfRange : Reject::None;
    };
    if (has_px && bad_px(n.px) != Reject::None) return rej(bad_px(n.px));
    if (stop && bad_px(n.stop_px) != Reject::None) return rej(bad_px(n.stop_px));
    if (peg && (n.peg == PegRef::None || n.peg > PegRef::Mid)) return rej(Reject::BadPx);
    if (peg && (n.peg_offset >= kMaxPegOffset || n.peg_offset <= -kMaxPegOffset)) return rej(Reject::PxOutOfRange);
    const bool may_rest = collecting(S.ph) || stop || peg || (n.type == OrdType::Limit && !immediate);
    if (may_rest && pool.in_use() >= pool.capacity()) return rej(Reject::PoolExhausted);

    Taker t;
    t.owner = n.owner, t.cl_id = n.cl_id, t.side = n.side, t.type = n.type, t.tif = n.tif;
    t.px = has_px ? n.px : kNoPx;
    t.leaves = n.qty, t.stp_group = n.stp_group, t.stp = n.stp;
    t.flags = static_cast<std::uint8_t>((post ? kPostOnly : 0) | (iceberg ? kIceberg : 0));

    if (post) {
        const Px ob = S.best(opposite(n.side));
        if (ob != kNoPx && crosses(n.side, ob, n.px)) return rej(Reject::PostOnlyWouldCross);
    }
    if (n.tif == Tif::Fok) {
        const Reject r = fok_check(S, t);
        if (r != Reject::None) return rej(r);
    }
    if (peg) {
        if (S.pegs.empty()) S.peg_bid = reference_px(S, Side::Buy), S.peg_ask = reference_px(S, Side::Sell);
        t.px = peg_target(S, n.side, n.peg, n.peg_offset);
    }

    t.id = next_id++;
    Event a;
    a.kind = Event::Kind::Accepted;
    a.sym = n.sym, a.id = t.id, a.owner = n.owner, a.cl_id = n.cl_id, a.side = n.side, a.px = t.px;
    a.qty = n.qty;
    // leaves = the most this order can ever show: 0 for a stop or an unpriceable peg, the slice size for an iceberg.
    a.leaves = stop || (peg && t.px == kNoPx) ? 0 : iceberg ? n.display_qty : n.qty;
    emit(sink, a);
    if (peg && t.px == kNoPx) {
        cancel_taker(S, t, CancelReason::MarketNoLiquidity, sink);
        return t.id;
    }

    if (!stop && S.ph == Phase::Continuous) {
        const Stop st = match(S, t, sink);
        if (!settle(S, t, st, sink)) return t.id;
    }
    const std::uint32_t at = pool.acquire();  // cannot fail: in_use < capacity at entry and matching only frees
    Order& o = pool[at];
    o = Order{};
    o.id = t.id, o.px = t.px, o.leaves = t.leaves, o.cl_id = t.cl_id, o.owner = t.owner;
    o.stp_group = t.stp_group, o.sym = n.sym, o.flags = t.flags, o.side = t.side, o.tif = t.tif, o.stp = t.stp;
    o.type = t.type;
    if (iceberg || stop || peg) {
        Ext& x = ext_slot(at);
        x = Ext{};
        if (iceberg) x.display = n.display_qty;
        if (stop) x.stop_px = n.stop_px;
        if (peg) x.peg = n.peg, x.offset = n.peg_offset;
    }
    map.insert(o.id, at);
    ++S.n_orders;
    if (peg) S.pegs.insert(o.id);
    if (stop) {
        o.where = Where::Stop;
        S.stops[static_cast<int>(o.side)].insert(stop_key(at));
    } else if (o.type == OrdType::Market) {
        rest_market(S, at, t.leaves);  // only reachable in an auction phase
    } else {
        rest_on_book(S, at, t.leaves);
    }
    return t.id;
}

}  // namespace meridian::exchange
