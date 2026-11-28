// Engine: cancel, modify (ARCHITECTURE 6.4 rules 5 and 1-4) and SetPhase (rule 10).
#include <algorithm>

#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

void Engine::Impl::cancel_resting(SymState& S, std::uint32_t idx, CancelReason why, EventSink& sink) {
    const Order& o = pool[idx];
    Event e;
    e.kind = Event::Kind::Cancelled;
    e.sym = S.spec.id, e.id = o.id, e.owner = o.owner, e.cl_id = o.cl_id, e.side = o.side, e.px = o.px;
    e.qty = total(idx), e.leaves = 0, e.cancel = why;
    emit(sink, e);
    destroy(S, idx);
}

void Engine::Impl::cancel(const CancelOrder& c, EventSink& sink) {
    SymState* S = find(c.sym);
    if (!S) return reject(sink, c.sym, c.id, c.owner, 0, Side::Buy, 0, 0, Reject::UnknownSymbol);
    const std::uint32_t at = map.find(c.id);
    if (at == OrderMap::kAbsent || pool[at].sym != c.sym)
        return reject(sink, c.sym, c.id, c.owner, 0, Side::Buy, 0, 0, Reject::UnknownOrder);
    const Order& o = pool[at];
    if (o.owner != c.owner) return reject(sink, c.sym, c.id, c.owner, o.cl_id, o.side, o.px, total(at), Reject::NotOwner);
    cancel_resting(*S, at, CancelReason::User, sink);
}

void Engine::Impl::modify(const ModifyOrder& m, EventSink& sink) {
    SymState* Sp = find(m.sym);
    if (!Sp) return reject(sink, m.sym, m.id, m.owner, 0, Side::Buy, m.new_px, m.new_qty, Reject::UnknownSymbol);
    SymState& S = *Sp;
    const std::uint32_t at = map.find(m.id);
    if (at == OrderMap::kAbsent || pool[at].sym != m.sym)
        return reject(sink, m.sym, m.id, m.owner, 0, Side::Buy, m.new_px, m.new_qty, Reject::UnknownOrder);
    Order& o = pool[at];
    auto rej = [&](Reject r) { reject(sink, m.sym, o.id, m.owner, o.cl_id, o.side, m.new_px, m.new_qty, r); };
    if (o.owner != m.owner) return rej(Reject::NotOwner);
    if (m.new_qty <= 0) {  // modify to nothing is a cancel
        CancelOrder c;
        c.sym = m.sym, c.owner = m.owner, c.id = m.id;
        return cancel(c, sink);
    }
    if (S.ph == Phase::Closed || S.ph == Phase::Halted) return rej(Reject::WrongPhase);
    if (o.where == Where::Stop || o.where == Where::Pending) return rej(Reject::Unsupported);
    if (m.new_qty > S.spec.max_order_qty || m.new_qty % S.spec.lot != 0) return rej(Reject::BadQty);
    // Market orders have no price and a peg's price is not the owner's to set: new_px is ignored for both.
    const bool priced = o.type != OrdType::Market && o.type != OrdType::Peg;
    if (priced && m.new_px == kNoPx) return rej(Reject::BadPx);
    if (priced && (m.new_px < S.spec.min_px || m.new_px > S.spec.max_px)) return rej(Reject::PxOutOfRange);
    const Px px = priced ? m.new_px : o.px;
    const bool shrink = px == o.px && m.new_qty < total(at);
    if (!shrink && (o.flags & kPostOnly) != 0) {
        const Px ob = S.best(opposite(o.side));
        if (ob != kNoPx && crosses(o.side, ob, px)) return rej(Reject::PostOnlyWouldCross);
    }

    Event rep;
    rep.kind = Event::Kind::Replaced;
    rep.sym = m.sym, rep.id = o.id, rep.owner = o.owner, rep.cl_id = o.cl_id, rep.side = o.side, rep.px = px;
    rep.qty = m.new_qty;

    if (o.where == Where::Parked) {  // not in any queue: only the quantity changes
        o.leaves = m.new_qty;
        rep.leaves = 0;
        return emit(sink, rep);
    }
    if (shrink) {  // rule 5: keep priority; an iceberg gives up its reserve before its visible slice
        const Qty visible = std::min(o.leaves, m.new_qty);
        node_of(S, o).qty -= o.leaves - visible;
        o.leaves = visible;
        if ((o.flags & kIceberg) != 0) ext[at].hidden = m.new_qty - visible;
        S.dirty = true;
        rep.leaves = visible;
        return emit(sink, rep);
    }
    // Every other case: leave the book, re-enter with a new queue_seq and possible matching, same OrderId.
    detach(S, at);
    o.px = px;
    Taker t = taker_of(at);
    t.leaves = m.new_qty;
    rep.leaves = display_cap(at, m.new_qty);
    emit(sink, rep);
    run_slot(S, at, t, sink);
}

void Engine::Impl::set_phase(const SetPhase& p, EventSink& sink) {
    SymState* S = find(p.sym);
    if (!S) return reject(sink, p.sym, 0, 0, 0, Side::Buy, 0, 0, Reject::UnknownSymbol, p.phase);
    if (p.phase > Phase::Halted) return reject(sink, p.sym, 0, 0, 0, Side::Buy, 0, 0, Reject::Unsupported, p.phase);
    // The two auction transitions of rule 10, plus any other way back into Continuous (the book there is never crossed).
    if ((p.phase == Phase::Continuous && S->ph != Phase::Continuous) ||
        (p.phase == Phase::Closed && S->ph == Phase::ClosingAuction))
        uncross(*S, p.phase, sink);
    S->ph = p.phase;
    S->dirty = false;  // a phase change on its own publishes no indication
    Event e;
    e.kind = Event::Kind::PhaseChanged;
    e.sym = p.sym, e.phase = p.phase;
    emit(sink, e);
}

}  // namespace meridian::exchange
