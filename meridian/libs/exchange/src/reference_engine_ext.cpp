// ReferenceEngine: per-command sequencing, stops (rule 7), pegs (rule 9), phases and auctions (rules 10-11).
// The uncross here is its own brute-force implementation; it does not call uncross_price().
#include <algorithm>
#include <cstdlib>

#include "reference_impl.hpp"

namespace meridian::exchange {

OrderId ReferenceEngine::Impl::submit(const Command& c, EventSink& sink) {
    now = c.ts;
    SymbolId sym = c.n.sym;
    if (c.kind == Command::Kind::Cancel) sym = c.c.sym;
    if (c.kind == Command::Kind::Modify) sym = c.m.sym;
    if (c.kind == Command::Kind::Phase) sym = c.p.sym;
    const auto it = syms.find(sym);
    Sym* S = it == syms.end() ? nullptr : &it->second;
    int budget = S ? S->spec.max_stop_cascade : 0;
    if (S) {
        S->traded = false;
        drain(*S, budget, sink);
        S->traded = S->changed = false;
    }
    OrderId id = 0;
    switch (c.kind) {
        case Command::Kind::New: id = new_order(c.n, sink); break;
        case Command::Kind::Cancel: cancel(c.c, sink); break;
        case Command::Kind::Modify: modify(c.m, sink); break;
        case Command::Kind::Phase: set_phase(c.p, sink); break;
    }
    if (!S) return id;
    if (S->ph == Phase::Continuous) collect(*S);
    do {
        drain(*S, budget, sink);
    } while (reprice(*S, sink));
    if (S->changed && in_auction(S->ph)) cross_event(*S, Event::Kind::Imbalance, cross(*S), sink);
    return id;
}

void ReferenceEngine::Impl::collect(Sym& S) {
    if (!S.traded) return;
    S.traded = false;
    if (S.n_stop == 0) return;
    for (const Side side : {Side::Buy, Side::Sell}) {
        std::vector<ROrder*> hit;
        for (ROrder& o : S.v)
            if (o.st == RState::Stop && o.side == side && (side == Side::Buy ? S.last >= o.stop_px : S.last <= o.stop_px))
                hit.push_back(&o);
        std::sort(hit.begin(), hit.end(), [side](const ROrder* a, const ROrder* b) {
            if (a->stop_px != b->stop_px) return side == Side::Buy ? a->stop_px < b->stop_px : a->stop_px > b->stop_px;
            return a->id < b->id;
        });
        for (ROrder* o : hit) o->st = RState::Pending, o->fired = fire_seq++;
    }
}

void ReferenceEngine::Impl::drain(Sym& S, int& budget, EventSink& sink) {
    while (S.ph == Phase::Continuous && budget > 0 && S.n_stop > 0) {
        const ROrder* next = nullptr;
        for (const ROrder& o : S.v)
            if (o.st == RState::Pending && (!next || o.fired < next->fired)) next = &o;
        if (!next) return;
        --budget;
        ROrder t = *next;
        S.erase(t.id);
        t.type = t.type == OrdType::Stop ? OrdType::Market : OrdType::Limit;
        Event e = event_for(Event::Kind::StopTriggered, t);
        e.qty = t.rem, e.leaves = t.disp > 0 ? std::min(t.disp, t.rem) : t.rem;
        emit(sink, e);
        trade_or_rest(S, t, sink);
        collect(S);
    }
}

Px ReferenceEngine::Impl::peg_price(const Sym& S, Side side, PegRef ref, Px off) const {
    const bool buy = side == Side::Buy;
    const __int128 lo = S.spec.min_px, hi = S.spec.max_px;
    const Px bid = S.best(Side::Buy, true), ask = S.best(Side::Sell, true);
    __int128 p = 0;
    if (ref == PegRef::Primary) {
        if ((buy ? bid : ask) == kNoPx) return kNoPx;
        p = static_cast<__int128>(buy ? bid : ask) + off;
    } else if (ref == PegRef::Mid) {
        if (bid == kNoPx || ask == kNoPx) return kNoPx;
        const __int128 sum = static_cast<__int128>(bid) + ask;
        __int128 half = sum / 2;  // truncates toward zero; fix up to floor, then to ceiling for sells
        if (sum % 2 != 0 && sum < 0) half -= 1;
        if (!buy && sum % 2 != 0) half += 1;
        p = half + off;
    } else {
        const Px other = buy ? ask : bid;
        if (other == kNoPx) return kNoPx;
        p = static_cast<__int128>(other) + (buy ? -static_cast<__int128>(off) : static_cast<__int128>(off));
        // one tick inside the real opposite best and inside any opposite order, pegs included
        for (const ROrder& o : S.v) {
            if (o.st != RState::Book || o.side == side) continue;
            p = buy ? std::min<__int128>(p, static_cast<__int128>(o.px) - 1) : std::max<__int128>(p, static_cast<__int128>(o.px) + 1);
        }
        p = buy ? std::min<__int128>(p, static_cast<__int128>(other) - 1) : std::max<__int128>(p, static_cast<__int128>(other) + 1);
        if (buy ? p < lo : p > hi) return kNoPx;
    }
    return static_cast<Px>(std::clamp(p, lo, hi));
}

bool ReferenceEngine::Impl::reprice(Sym& S, EventSink& sink) {
    if (S.n_peg == 0) return false;
    std::vector<OrderId> pegs;
    for (const ROrder& o : S.v)
        if (o.type == OrdType::Peg) pegs.push_back(o.id);
    const Px bid = S.best(Side::Buy, true), ask = S.best(Side::Sell, true);
    if (bid == S.peg_bid && ask == S.peg_ask) return false;
    S.peg_bid = bid, S.peg_ask = ask;
    std::sort(pegs.begin(), pegs.end());
    for (const OrderId id : pegs) {
        const int i = S.find(id);
        if (i < 0) continue;  // filled or cancelled earlier in this pass
        ROrder t = S.v[static_cast<std::size_t>(i)];
        // Price it as if it were not in the book.
        S.erase(id);
        const Px target = peg_price(S, t.side, t.peg, t.off);
        if (target == t.px) {
            S.add(t);
            continue;
        }
        if (t.st == RState::Book) S.changed = true;
        t.px = target;
        Event e = event_for(Event::Kind::PegRepriced, t);
        e.qty = t.rem, e.leaves = target == kNoPx ? 0 : t.rem;
        emit(sink, e);
        if (target == kNoPx) {
            t.st = RState::Parked;
            S.add(t);
        } else {
            trade_or_rest(S, t, sink);
        }
        collect(S);
    }
    return true;
}

// Rule 11 by brute force: filter the candidate prices one criterion at a time.
ReferenceEngine::Impl::Cross ReferenceEngine::Impl::cross(const Sym& S) const {
    std::map<Px, std::pair<Qty, Qty>> cand;  // price -> (D, S)
    for (const ROrder& o : S.v)
        if (o.st == RState::Book) cand[o.px] = {0, 0};
    for (auto& [p, ds] : cand)
        for (const ROrder& o : S.v) {
            if (o.st != RState::Book && o.st != RState::Mkt) continue;
            const bool mkt = o.st == RState::Mkt;
            if (o.side == Side::Buy && (mkt || o.px >= p)) ds.first += o.rem;
            if (o.side == Side::Sell && (mkt || o.px <= p)) ds.second += o.rem;
        }
    Qty vol = 0;
    for (const auto& [p, ds] : cand) vol = std::max(vol, std::min(ds.first, ds.second));
    if (vol == 0) return {};
    Qty imb = -1;
    for (const auto& [p, ds] : cand) {
        const Qty i = std::llabs(ds.first - ds.second);
        if (std::min(ds.first, ds.second) == vol && (imb < 0 || i < imb)) imb = i;
    }
    std::vector<Px> tied;
    bool up = true, down = true;
    for (const auto& [p, ds] : cand) {
        if (std::min(ds.first, ds.second) != vol || std::llabs(ds.first - ds.second) != imb) continue;
        tied.push_back(p);
        up = up && ds.first > ds.second;
        down = down && ds.first < ds.second;
    }
    Px px = tied.front();
    if (up) {
        px = tied.back();
    } else if (!down) {
        const __int128 ref = S.spec.ref_px;
        auto gap = [ref](Px p) { return p > ref ? static_cast<__int128>(p) - ref : ref - static_cast<__int128>(p); };
        for (const Px p : tied)
            if (gap(p) < gap(px)) px = p;
    }
    const auto& ds = cand.at(px);
    return Cross{px, vol, imb, ds.second > ds.first ? Side::Sell : Side::Buy};
}

void ReferenceEngine::Impl::cross_event(Sym& S, Event::Kind kind, const Cross& x, EventSink& sink) {
    Event e;
    e.kind = kind;
    e.sym = S.spec.id;
    e.ind_px = x.px, e.paired = x.paired, e.imbalance = x.imbalance, e.imb_side = x.side;
    e.phase = S.ph;
    emit(sink, e);
}

void ReferenceEngine::Impl::uncross(Sym& S, Phase to, EventSink& sink) {
    const Cross x = cross(S);
    if (x.paired > 0) {
        cross_event(S, Event::Kind::Uncross, x, sink);
        auto head = [&S](Side side) {
            const ROrder* h = nullptr;
            for (const ROrder& o : S.v) {
                if (o.side != side || (o.st != RState::Book && o.st != RState::Mkt)) continue;
                const bool om = o.st == RState::Mkt;
                const bool hm = h && h->st == RState::Mkt;
                if (!h || (om && !hm) || (om && hm && o.qs < h->qs) || (!om && !hm && better(o, *h))) h = &o;
            }
            return h->id;
        };
        for (Qty left = x.paired; left > 0;) {
            const OrderId bid = head(Side::Buy), sid = head(Side::Sell);
            ROrder& b = S.v[static_cast<std::size_t>(S.find(bid))];
            ROrder& s = S.v[static_cast<std::size_t>(S.find(sid))];
            const Qty q = std::min({b.vis, s.vis, left});
            b.vis -= q, b.rem -= q, s.vis -= q, s.rem -= q;
            left -= q;
            Event e = event_for(Event::Kind::Trade, b);
            e.px = x.px, e.qty = q, e.leaves = b.rem;
            e.trade.match_seq = mseq++, e.trade.sym = b.sym, e.trade.taker = b.id, e.trade.maker = s.id;
            e.trade.taker_owner = b.owner, e.trade.maker_owner = s.owner, e.trade.px = x.px, e.trade.qty = q;
            e.trade.taker_side = Side::Buy, e.trade.maker_done = s.rem == 0, e.trade.taker_done = b.rem == 0;
            e.trade.auction = true;
            S.last = x.px;
            S.traded = true;
            emit(sink, e);
            after_fill(S, bid, sink);  // may erase: b and s are not used past this point
            after_fill(S, sid, sink);
        }
    }
    std::vector<ROrder> gone = S.v;
    std::sort(gone.begin(), gone.end(), [](const ROrder& a, const ROrder& b) { return a.id < b.id; });
    for (const ROrder& o : gone) {
        if (o.st == RState::Stop || o.st == RState::Pending) continue;
        const bool unfilled = o.st == RState::Mkt || o.tif == Tif::AtOpen || o.tif == Tif::AtClose;
        if (!unfilled && to != Phase::Closed) continue;
        cancel_event(sink, o, o.rem, 0, unfilled ? CancelReason::AuctionUnfilled : CancelReason::Expired);
        S.erase(o.id);
    }
}

void ReferenceEngine::Impl::set_phase(const SetPhase& p, EventSink& sink) {
    const auto it = syms.find(p.sym);
    if (it == syms.end()) return reject(sink, p.sym, 0, 0, 0, Side::Buy, 0, 0, Reject::UnknownSymbol, p.phase);
    if (static_cast<int>(p.phase) > 6) return reject(sink, p.sym, 0, 0, 0, Side::Buy, 0, 0, Reject::Unsupported, p.phase);
    Sym& S = it->second;
    const bool reopen = p.phase == Phase::Continuous && S.ph != Phase::Continuous;
    const bool close = p.phase == Phase::Closed && S.ph == Phase::ClosingAuction;
    if (reopen || close) uncross(S, p.phase, sink);
    S.ph = p.phase;
    S.changed = false;
    Event e;
    e.kind = Event::Kind::PhaseChanged;
    e.sym = p.sym, e.phase = p.phase;
    emit(sink, e);
}

}  // namespace meridian::exchange
