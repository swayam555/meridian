// Engine: peg reference, target price and repricing (rule 9). The reference is computed from non-peg orders only.
#include <algorithm>
#include <limits>

#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

namespace {
Px sat_add(Px a, Px b) {
    if (b > 0 && a > std::numeric_limits<Px>::max() - b) return std::numeric_limits<Px>::max();
    if (b < 0 && a < std::numeric_limits<Px>::min() - b) return std::numeric_limits<Px>::min();
    return a + b;
}
}  // namespace

// Best price on a side that holds at least one order which is not a peg.
Px Engine::Impl::reference_px(const SymState& S, Side s) const {
    const LadderSide& ls = S.sd[static_cast<int>(s)];
    std::int64_t i = s == Side::Buy ? ls.bm.highest() : ls.bm.lowest();
    while (i >= 0) {
        const std::uint64_t u = static_cast<std::uint64_t>(i);
        for (std::uint32_t at = ls.lv[u].head; at != kNil; at = pool[at].next)
            if (pool[at].type != OrdType::Peg) return S.px_of(u);
        if (s == Side::Buy) i = u == 0 ? -1 : ls.bm.prev_le(u - 1);
        else i = u + 1 >= S.ticks() ? -1 : ls.bm.next_ge(u + 1);
    }
    return kNoPx;
}

// kNoPx = no price (reference undefined, or a Market peg that cannot be placed inside the range without crossing).
Px Engine::Impl::peg_target(const SymState& S, Side side, PegRef ref, Px offset) const {
    const bool buy = side == Side::Buy;
    const Px bid = reference_px(S, Side::Buy), ask = reference_px(S, Side::Sell);
    const Px lo = S.spec.min_px, hi = S.spec.max_px;
    if (ref == PegRef::Market) {
        const Px base = buy ? ask : bid;
        if (base == kNoPx) return kNoPx;
        Px t = sat_add(base, buy ? -offset : offset);
        const Px any = S.best(opposite(side));  // never cross: also stay inside opposite pegs
        if (buy) {
            t = std::min(t, base - 1);
            if (any != kNoPx) t = std::min(t, any - 1);
            return t < lo ? kNoPx : std::min(t, hi);
        }
        t = std::max(t, sat_add(base, 1));
        if (any != kNoPx) t = std::max(t, sat_add(any, 1));
        return t > hi ? kNoPx : std::max(t, lo);
    }
    Px base;
    if (ref == PegRef::Primary) {
        base = buy ? bid : ask;
        if (base == kNoPx) return kNoPx;
    } else {  // Mid: floor for buys, ceiling for sells (ask - bid is within the ladder range, so no overflow)
        if (bid == kNoPx || ask == kNoPx) return kNoPx;
        base = bid + ((ask - bid + (buy ? 0 : 1)) >> 1);
    }
    return std::clamp(sat_add(base, offset), lo, hi);
}

// If the reference moved, reprice every peg once, in OrderId order. Returns false when there was nothing to do.
bool Engine::Impl::reprice_pegs(SymState& S, EventSink& sink) {
    if (S.pegs.empty()) return false;
    const Px bid = reference_px(S, Side::Buy), ask = reference_px(S, Side::Sell);
    if (bid == S.peg_bid && ask == S.peg_ask) return false;
    S.peg_bid = bid, S.peg_ask = ask;
    for (auto it = S.pegs.begin(); it != S.pegs.end();) {
        const OrderId id = *it;
        const std::uint32_t at = map.find(id);
        Order& o = pool[at];
        const Px target = peg_target(S, o.side, ext[at].peg, ext[at].offset);
        if (target != o.px) {  // a parked peg has px == kNoPx
            detach(S, at);
            o.px = target;
            Taker t = taker_of(at);
            Event e;
            e.kind = Event::Kind::PegRepriced;
            e.sym = S.spec.id, e.id = o.id, e.owner = o.owner, e.cl_id = o.cl_id, e.side = o.side, e.px = target;
            e.qty = t.leaves, e.leaves = target == kNoPx ? 0 : t.leaves;
            emit(sink, e);
            if (target == kNoPx) o.where = Where::Parked;
            else run_slot(S, at, t, sink);  // may match, and may remove this and other pegs from the set
            collect_stops(S);
        }
        it = S.pegs.upper_bound(id);
    }
    return true;
}

}  // namespace meridian::exchange
