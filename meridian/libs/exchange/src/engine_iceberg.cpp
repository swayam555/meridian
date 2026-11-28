// Engine: order storage shared by all types (intrusive queues, detach / destroy, resting) and the iceberg refill.
#include <algorithm>

#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

void Engine::Impl::push_back(LevelNode& L, std::uint32_t idx) {
    Order& o = pool[idx];
    o.prev = L.tail;
    o.next = kNil;
    if (L.tail != kNil) pool[L.tail].next = idx;
    else L.head = idx;
    L.tail = idx;
    L.qty += o.leaves;
    ++L.count;
}

void Engine::Impl::remove(LevelNode& L, std::uint32_t idx) {
    Order& o = pool[idx];
    if (o.prev != kNil) pool[o.prev].next = o.next;
    else L.head = o.next;
    if (o.next != kNil) pool[o.next].prev = o.prev;
    else L.tail = o.prev;
    L.qty -= o.leaves;
    --L.count;
    o.prev = o.next = kNil;
}

void Engine::Impl::link_tail(SymState& S, std::uint32_t idx) {
    Order& o = pool[idx];
    LadderSide& ls = S.sd[static_cast<int>(o.side)];
    const std::uint64_t k = S.slot(o.px);
    push_back(ls.lv[k], idx);
    ls.bm.set(k);
    o.where = Where::Book;
    S.dirty = true;
}

// Takes the order out of whatever structure holds it; it stays live (id map, pool slot, peg set).
void Engine::Impl::detach(SymState& S, std::uint32_t idx) {
    Order& o = pool[idx];
    switch (o.where) {
        case Where::Book: {
            LadderSide& ls = S.sd[static_cast<int>(o.side)];
            const std::uint64_t k = S.slot(o.px);
            remove(ls.lv[k], idx);
            if (ls.lv[k].count == 0) ls.bm.clear(k);
            if ((o.flags & kIceberg) != 0) S.ice.erase(o.id);
            S.dirty = true;
            break;
        }
        case Where::MktQ:
            remove(S.mkt[static_cast<int>(o.side)], idx);
            S.dirty = true;
            break;
        case Where::Stop: S.stops[static_cast<int>(o.side)].erase(stop_key(idx)); break;
        case Where::Pending: remove(S.pending, idx); break;
        case Where::Parked:
        case Where::Detached: break;
    }
    o.where = Where::Detached;
}

void Engine::Impl::destroy(SymState& S, std::uint32_t idx) {
    detach(S, idx);
    const Order& o = pool[idx];
    if (o.type == OrdType::Peg) S.pegs.erase(o.id);
    map.erase(o.id);
    pool.release(idx);
    --S.n_orders;
}

Ext& Engine::Impl::ext_slot(std::uint32_t idx) {
    if (ext.empty()) ext.resize(pool.capacity());  // allocated only once the first iceberg / stop / peg appears
    return ext[idx];
}

Qty Engine::Impl::total(std::uint32_t idx) const {
    return pool[idx].leaves + ((pool[idx].flags & kIceberg) != 0 ? ext[idx].hidden : 0);
}

// Puts a detached order with `qty` total remaining at the back of its level, showing one slice if it is an iceberg.
void Engine::Impl::rest_on_book(SymState& S, std::uint32_t idx, Qty qty) {
    Order& o = pool[idx];
    o.leaves = qty;
    if ((o.flags & kIceberg) != 0) {
        Ext& x = ext[idx];
        o.leaves = std::min(x.display, qty);
        x.hidden = qty - o.leaves;
        S.ice.insert(o.id);
    }
    o.queue_seq = qseq++;
    link_tail(S, idx);
}

void Engine::Impl::rest_market(SymState& S, std::uint32_t idx, Qty qty) {
    Order& o = pool[idx];
    o.leaves = qty;
    o.queue_seq = qseq++;
    o.where = Where::MktQ;
    push_back(S.mkt[static_cast<int>(o.side)], idx);
    S.dirty = true;
}

// The visible quantity of a resting order has just reached zero: refill from the reserve (rule 8) or remove it.
void Engine::Impl::slice_done(SymState& S, std::uint32_t idx, EventSink& sink) {
    Order& o = pool[idx];
    if ((o.flags & kIceberg) == 0 || ext[idx].hidden == 0) return destroy(S, idx);
    Ext& x = ext[idx];
    const Qty reserve = x.hidden;
    detach(S, idx);
    rest_on_book(S, idx, reserve);
    Event e;
    e.kind = Event::Kind::IcebergRefill;
    e.sym = S.spec.id, e.id = o.id, e.owner = o.owner, e.cl_id = o.cl_id, e.side = o.side, e.px = o.px;
    e.qty = o.leaves, e.leaves = reserve;
    emit(sink, e);
}

}  // namespace meridian::exchange
