// Private: shared by reference_engine.cpp (orders, matching, cancel, modify) and reference_engine_ext.cpp (stops,
// pegs, auctions, per-command sequencing). Deliberately naive: per symbol one unordered vector of live orders, and
// every question is answered by scanning it. Shares no code or data structure with Engine.
#pragma once
#include <map>
#include <vector>

#include "meridian/exchange/reference_engine.hpp"

namespace meridian::exchange {

enum class RState : std::uint8_t { Book, Mkt, Stop, Pending, Parked };

struct ROrder {
    OrderId id = 0;
    OwnerId owner = 0;
    ClientOrderId cl = 0;
    SymbolId sym = 0;
    Side side = Side::Buy;
    OrdType type = OrdType::Limit;
    Tif tif = Tif::Day;
    StpMode stp = StpMode::None;
    std::uint32_t grp = 0;
    bool post = false;
    Px px = kNoPx;
    Qty rem = 0;   // total remaining
    Qty vis = 0;   // what can be matched right now (== rem except for icebergs on the book)
    Qty disp = 0;  // iceberg slice size, 0 for plain orders
    Px stop_px = kNoPx, off = 0;
    PegRef peg = PegRef::None;
    Seq qs = 0;
    std::uint64_t fired = 0;  // position in the pending-trigger queue
    RState st = RState::Book;
};

// Higher priority on the order's own side: buys want high prices, sells low; ties by earlier queue_seq.
inline bool better(const ROrder& a, const ROrder& b) {
    if (a.px != b.px) return a.side == Side::Buy ? a.px > b.px : a.px < b.px;
    return a.qs < b.qs;
}
inline bool px_ok(Side taker, Px maker_px, Px limit) { return taker == Side::Buy ? maker_px <= limit : maker_px >= limit; }
inline bool in_auction(Phase p) {
    return p == Phase::PreOpen || p == Phase::OpeningAuction || p == Phase::PreClose || p == Phase::ClosingAuction;
}

struct ReferenceEngine::Impl {
    struct Sym final : detail::IBook {
        SymbolSpec spec;
        Phase ph = Phase::Continuous;
        Px last = kNoPx;
        std::vector<ROrder> v;
        Px peg_bid = kNoPx, peg_ask = kNoPx;
        bool traded = false, changed = false;
        // How many orders in v are stops (untriggered or pending) and pegs, so that the per-command stop and peg
        // steps can skip their scans. Every insertion and removal goes through add() / erase().
        int n_stop = 0, n_peg = 0;
        static bool is_stop(const ROrder& o) { return o.st == RState::Stop || o.st == RState::Pending; }
        void add(const ROrder& o) {
            n_stop += is_stop(o);
            n_peg += o.type == OrdType::Peg;
            v.push_back(o);
        }

        int find(OrderId id) const {
            for (std::size_t i = 0; i < v.size(); ++i)
                if (v[i].id == id) return static_cast<int>(i);
            return -1;
        }
        void erase(OrderId id) {
            const auto it = v.begin() + find(id);
            n_stop -= is_stop(*it);
            n_peg -= it->type == OrdType::Peg;
            v.erase(it);
        }
        Px best(Side s, bool skip_pegs = false) const {
            Px b = kNoPx;
            for (const ROrder& o : v)
                if (o.st == RState::Book && o.side == s && !(skip_pegs && o.type == OrdType::Peg) &&
                    (b == kNoPx || (s == Side::Buy ? o.px > b : o.px < b)))
                    b = o.px;
            return b;
        }
        Px best_bid() const override { return best(Side::Buy); }
        Px best_ask() const override { return best(Side::Sell); }
        Qty qty_at(Side s, Px p) const override;
        int depth(Side s, std::span<Level> out) const override;
        std::int64_t queue_ahead(OrderId id) const override;
        Px last_trade_px() const override { return last; }
        Phase phase() const override { return ph; }
    };

    EngineConfig cfg;
    std::map<SymbolId, Sym> syms;
    OrderId next_id = 1;
    Seq seq = 1, mseq = 1, qseq = 1;
    std::uint64_t fire_seq = 1;
    Ts now = 0;

    std::size_t live() const {
        std::size_t n = 0;
        for (const auto& kv : syms) n += kv.second.v.size();
        return n;
    }
    static Event event_for(Event::Kind k, const ROrder& o) {
        Event e;
        e.kind = k;
        e.sym = o.sym, e.id = o.id, e.owner = o.owner, e.cl_id = o.cl, e.side = o.side, e.px = o.px;
        return e;
    }
    void emit(EventSink& sink, Event e) {
        e.seq = seq++;
        e.ts = now;
        sink.on_event(e);
    }
    void reject(EventSink&, SymbolId, OrderId, OwnerId, ClientOrderId, Side, Px, Qty, Reject, Phase = Phase::Continuous);
    void cancel_event(EventSink&, const ROrder&, Qty qty, Qty leaves, CancelReason);

    // reference_engine.cpp
    enum class End { Done, Stp, Sweep, Dry };
    End run(Sym&, ROrder& taker, EventSink&);
    void after_fill(Sym&, OrderId maker, EventSink&);
    void rest(Sym&, ROrder&);
    void trade_or_rest(Sym&, ROrder taker, EventSink&);
    OrderId new_order(const NewOrder&, EventSink&);
    Reject fok(const Sym&, const ROrder&) const;
    void cancel(const CancelOrder&, EventSink&);
    void modify(const ModifyOrder&, EventSink&);
    // reference_engine_ext.cpp
    OrderId submit(const Command&, EventSink&);
    void set_phase(const SetPhase&, EventSink&);
    void collect(Sym&);
    void drain(Sym&, int& budget, EventSink&);
    Px peg_price(const Sym&, Side, PegRef, Px off) const;
    bool reprice(Sym&, EventSink&);
    struct Cross {
        Px px = kNoPx;
        Qty paired = 0, imbalance = 0;
        Side side = Side::Buy;
    };
    Cross cross(const Sym&) const;
    void cross_event(Sym&, Event::Kind, const Cross&, EventSink&);
    void uncross(Sym&, Phase to, EventSink&);
};

}  // namespace meridian::exchange
