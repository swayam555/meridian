// Engine: uncross price (rule 11), indicative / Imbalance events and the uncross itself.
#include <algorithm>
#include <limits>

#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

namespace {
Qty sat_add(Qty a, Qty b) { return a > std::numeric_limits<Qty>::max() - b ? std::numeric_limits<Qty>::max() : a + b; }
std::uint64_t dist(Px a, Px b) {
    return a > b ? static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b)
                 : static_cast<std::uint64_t>(b) - static_cast<std::uint64_t>(a);
}
}  // namespace

UncrossResult uncross_price(std::span<const AuctionLevel> lv, Qty market_buy, Qty market_sell, Px ref_px) {
    // D(p) = market buys + limit buys at >= p; built as suffix sums. S(p) is a running prefix sum.
    std::vector<Qty> demand(lv.size());
    Qty d = market_buy;
    for (std::size_t i = lv.size(); i-- > 0;) demand[i] = d = sat_add(d, lv[i].buy);

    UncrossResult best;
    bool all_buy = true, all_sell = true;  // pressure over the candidates tied on volume and imbalance
    Px low = kNoPx, high = kNoPx, near = kNoPx;
    Qty s = market_sell;
    for (std::size_t i = 0; i < lv.size(); ++i) {
        s = sat_add(s, lv[i].sell);
        if (lv[i].buy == 0 && lv[i].sell == 0) continue;
        const Qty vol = std::min(demand[i], s);
        const Qty imb = demand[i] > s ? demand[i] - s : s - demand[i];
        if (vol == 0 || vol < best.paired || (vol == best.paired && imb > best.imbalance)) continue;
        const Px p = lv[i].px;
        if (vol > best.paired || imb < best.imbalance) {  // new leader: restart the tie set
            best.paired = vol, best.imbalance = imb;
            all_buy = all_sell = true;
            low = near = p;
        }
        high = p;
        all_buy = all_buy && demand[i] > s;
        all_sell = all_sell && demand[i] < s;
        if (dist(p, ref_px) < dist(near, ref_px)) near = p;  // strict: an equal distance keeps the lower price
    }
    if (best.paired == 0) return UncrossResult{};
    best.px = all_buy ? high : all_sell ? low : near;
    Qty at_d = market_buy, at_s = market_sell;
    for (const AuctionLevel& l : lv) {
        if (l.px >= best.px) at_d = sat_add(at_d, l.buy);
        if (l.px <= best.px) at_s = sat_add(at_s, l.sell);
    }
    best.imb_side = at_s > at_d ? Side::Sell : Side::Buy;
    return best;
}

UncrossResult Engine::Impl::indicative(SymState& S) {
    std::vector<AuctionLevel>& v = curve;
    v.clear();
    const LadderSide& b = S.sd[0];
    const LadderSide& a = S.sd[1];
    auto next = [&](const LadderSide& ls, std::int64_t i) {
        const std::uint64_t u = static_cast<std::uint64_t>(i) + 1;
        return u >= S.ticks() ? std::int64_t{-1} : ls.bm.next_ge(u);
    };
    std::int64_t i = b.bm.lowest(), j = a.bm.lowest();
    while (i >= 0 || j >= 0) {
        const std::int64_t k = i < 0 ? j : j < 0 ? i : std::min(i, j);
        AuctionLevel l{S.px_of(static_cast<std::uint64_t>(k)), 0, 0};
        if (i == k) l.buy = b.lv[static_cast<std::size_t>(k)].qty, i = next(b, i);
        if (j == k) l.sell = a.lv[static_cast<std::size_t>(k)].qty, j = next(a, j);
        v.push_back(l);
    }
    for (const OrderId id : S.ice) {  // levels hold visible quantity only; the auction sees the reserve too
        const std::uint32_t at = map.find(id);
        const Order& o = pool[at];
        auto it = std::lower_bound(v.begin(), v.end(), o.px, [](const AuctionLevel& l, Px p) { return l.px < p; });
        Qty& q = o.side == Side::Buy ? it->buy : it->sell;
        q = sat_add(q, ext[at].hidden);
    }
    return uncross_price(v, S.mkt[0].qty, S.mkt[1].qty, S.spec.ref_px);
}

void Engine::Impl::auction_event(SymState& S, Event::Kind kind, const UncrossResult& u, EventSink& sink) {
    Event e;
    e.kind = kind;
    e.sym = S.spec.id;
    e.ind_px = u.px, e.paired = u.paired, e.imbalance = u.imbalance, e.imb_side = u.imb_side;
    e.phase = S.ph;
    emit(sink, e);
}

// Single-price execution: market orders first, then price-time, the head of the buy queue against the head of the
// sell queue. Iceberg reserves refill at the back of their level as in continuous trading. No STP.
void Engine::Impl::uncross(SymState& S, Phase to, EventSink& sink) {
    const UncrossResult u = indicative(S);
    if (u.paired > 0) {
        auction_event(S, Event::Kind::Uncross, u, sink);
        auto head = [&](Side s) {
            const int k = static_cast<int>(s);
            if (S.mkt[k].head != kNil) return S.mkt[k].head;
            const std::int64_t li = s == Side::Buy ? S.sd[k].bm.highest() : S.sd[k].bm.lowest();
            return S.sd[k].lv[static_cast<std::size_t>(li)].head;  // paired quantity guarantees an order is there
        };
        auto fill = [&](std::uint32_t at, Qty q) {
            Order& o = pool[at];
            o.leaves -= q;
            node_of(S, o).qty -= q;
        };
        for (Qty left = u.paired; left > 0;) {
            const std::uint32_t bi = head(Side::Buy), si = head(Side::Sell);
            Order& b = pool[bi];
            Order& s = pool[si];
            const Qty q = std::min({b.leaves, s.leaves, left});
            fill(bi, q);
            fill(si, q);
            left -= q;
            const Qty b_total = total(bi), s_total = total(si);
            Event e;
            e.kind = Event::Kind::Trade;
            e.sym = S.spec.id, e.id = b.id, e.owner = b.owner, e.cl_id = b.cl_id, e.side = Side::Buy;
            e.px = u.px, e.qty = q, e.leaves = b_total;
            e.trade = Trade{match_seq++, S.spec.id, b.id, s.id, b.owner, s.owner, u.px, q, Side::Buy, s_total == 0, b_total == 0, true};
            S.last_trade = u.px;
            S.traded = true;
            emit(sink, e);
            if (b.leaves == 0) slice_done(S, bi, sink);
            if (s.leaves == 0) slice_done(S, si, sink);
        }
    }
    // Cleanup, in OrderId order: market and AtOpen / AtClose remainders go; at the close everything on the book goes.
    std::vector<std::pair<OrderId, CancelReason>> gone;
    auto consider = [&](std::uint32_t at) {
        const Order& o = pool[at];
        if (o.where == Where::MktQ || o.tif == Tif::AtOpen || o.tif == Tif::AtClose)
            gone.emplace_back(o.id, CancelReason::AuctionUnfilled);
        else if (to == Phase::Closed) gone.emplace_back(o.id, CancelReason::Expired);
    };
    for (int sd = 0; sd < 2; ++sd) {
        for (std::uint32_t at = S.mkt[sd].head; at != kNil; at = pool[at].next) consider(at);
        const LadderSide& ls = S.sd[sd];
        for (std::int64_t i = ls.bm.lowest(); i >= 0;) {
            for (std::uint32_t at = ls.lv[static_cast<std::size_t>(i)].head; at != kNil; at = pool[at].next) consider(at);
            const std::uint64_t k = static_cast<std::uint64_t>(i) + 1;
            i = k >= S.ticks() ? -1 : ls.bm.next_ge(k);
        }
    }
    for (const OrderId id : S.pegs) {
        const std::uint32_t at = map.find(id);
        if (pool[at].where == Where::Parked) consider(at);
    }
    std::sort(gone.begin(), gone.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (const auto& [id, why] : gone) cancel_resting(S, map.find(id), why, sink);
}

}  // namespace meridian::exchange
