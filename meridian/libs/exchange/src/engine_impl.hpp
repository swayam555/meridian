// Private: Engine::Impl and per-symbol state. Shared by engine*.cpp, book_view.cpp, invariants.cpp.
#pragma once
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "meridian/core/arena.hpp"
#include "meridian/exchange/auction.hpp"
#include "meridian/exchange/engine.hpp"
#include "order_map.hpp"
#include "price_ladder.hpp"

namespace meridian::exchange {

namespace detail {

// Side data of icebergs, stops and pegs, indexed like the order pool.
struct Ext {
    Qty hidden = 0, display = 0;  // iceberg reserve and slice size
    Px stop_px = kNoPx;
    Px offset = 0;  // peg offset
    PegRef peg = PegRef::None;
};

struct SymState final : IBook {
    SymbolSpec spec;
    Phase ph = Phase::Continuous;
    Px last_trade = kNoPx;
    LadderSide sd[2];
    LevelNode mkt[2];  // market orders waiting for an uncross
    LevelNode pending;  // triggered stops not yet processed, FIFO
    std::set<std::pair<Px, OrderId>> stops[2];  // key: (stop_px, id) for buys, (-stop_px, id) for sells
    std::set<OrderId> pegs;  // every live peg, resting or parked
    std::set<OrderId> ice;   // icebergs resting on the book
    Px peg_bid = kNoPx, peg_ask = kNoPx;  // reference the pegs were last priced against
    bool traded = false, dirty = false;   // per command: a trade printed / the auction book changed
    std::uint32_t n_orders = 0;
    const Engine::Impl* eng = nullptr;

    std::uint64_t ticks() const { return static_cast<std::uint64_t>(spec.max_px - spec.min_px) + 1; }
    std::uint64_t slot(Px p) const { return static_cast<std::uint64_t>(p - spec.min_px); }
    Px px_of(std::uint64_t slot_idx) const { return spec.min_px + static_cast<Px>(slot_idx); }
    // Best price on a side or kNoPx.
    Px best(Side s) const;
    Px best_bid() const override { return best(Side::Buy); }
    Px best_ask() const override { return best(Side::Sell); }
    Qty qty_at(Side, Px) const override;
    int depth(Side, std::span<Level>) const override;
    std::int64_t queue_ahead(OrderId) const override;
    Px last_trade_px() const override { return last_trade; }
    Phase phase() const override { return ph; }
};

// An order being processed (new, or one that has just left the book to re-enter).
struct Taker {
    OrderId id = 0;
    OwnerId owner = 0;
    ClientOrderId cl_id = 0;
    Side side = Side::Buy;
    OrdType type = OrdType::Limit;
    Tif tif = Tif::Day;
    Px px = kNoPx;
    Qty leaves = 0;  // total remaining
    std::uint8_t flags = 0;
    std::uint32_t stp_group = 0;
    StpMode stp = StpMode::None;
};
enum class Stop : std::uint8_t { Done, NoCross, Stp, NoLiq, Sweep };

inline bool collecting(Phase p) {
    return p == Phase::PreOpen || p == Phase::OpeningAuction || p == Phase::PreClose || p == Phase::ClosingAuction;
}
inline bool crosses(Side taker_side, Px level_px, Px limit_px) {
    return taker_side == Side::Buy ? level_px <= limit_px : level_px >= limit_px;
}
inline constexpr Px kMaxPegOffset = Px{1} << 20;
}  // namespace detail

struct Engine::Impl {
    EngineConfig cfg;
    core::Pool<detail::Order> pool;
    std::vector<detail::Ext> ext;
    detail::OrderMap map;
    std::vector<std::unique_ptr<detail::SymState>> syms;  // ascending SymbolId
    std::vector<std::int32_t> sym_idx;                    // SymbolId -> index in syms, -1 if none
    std::vector<AuctionLevel> curve;                      // scratch for indicative()
    OrderId next_id = 1;
    Seq seq = 1, match_seq = 1, qseq = 1;
    Ts now = 0;

    explicit Impl(const EngineConfig& c) : cfg(c), pool(c.max_orders) {}
    detail::SymState* find(SymbolId s) const {
        return s < sym_idx.size() && sym_idx[s] >= 0 ? syms[static_cast<std::size_t>(sym_idx[s])].get() : nullptr;
    }
    void add_symbol(const SymbolSpec&);
    OrderId submit(const Command&, EventSink&);
    OrderId dispatch(const Command&, EventSink&);
    void finish_command(detail::SymState&, int budget, EventSink&);

    // engine.cpp
    void emit(EventSink& sink, Event& e) {
        e.seq = seq++;
        e.ts = now;
        sink.on_event(e);
    }
    void reject(EventSink&, SymbolId, OrderId, OwnerId, ClientOrderId, Side, Px, Qty, Reject, Phase = Phase::Continuous);
    detail::Taker taker_of(std::uint32_t idx) const;
    Qty display_cap(std::uint32_t idx, Qty qty) const;

    // engine_iceberg.cpp: storage
    void push_back(detail::LevelNode&, std::uint32_t idx);
    void remove(detail::LevelNode&, std::uint32_t idx);
    detail::LevelNode& node_of(detail::SymState& S, const detail::Order& o) {  // for Book and MktQ orders
        return o.where == detail::Where::MktQ ? S.mkt[static_cast<int>(o.side)]
                                              : S.sd[static_cast<int>(o.side)].lv[S.slot(o.px)];
    }
    void link_tail(detail::SymState&, std::uint32_t idx);
    void detach(detail::SymState&, std::uint32_t idx);
    void destroy(detail::SymState&, std::uint32_t idx);
    detail::Ext& ext_slot(std::uint32_t idx);
    Qty total(std::uint32_t idx) const;
    void rest_on_book(detail::SymState&, std::uint32_t idx, Qty);
    void rest_market(detail::SymState&, std::uint32_t idx, Qty);
    void slice_done(detail::SymState&, std::uint32_t idx, EventSink&);
    // engine_match.cpp
    OrderId new_order(const NewOrder&, EventSink&);
    detail::Stop match(detail::SymState&, detail::Taker&, EventSink&);
    Reject fok_check(const detail::SymState&, const detail::Taker&) const;
    void cancel_taker(detail::SymState&, detail::Taker&, CancelReason, EventSink&);
    bool settle(detail::SymState&, detail::Taker&, detail::Stop, EventSink&);
    void run_slot(detail::SymState&, std::uint32_t idx, detail::Taker&, EventSink&);
    // engine_modify.cpp
    void cancel(const CancelOrder&, EventSink&);
    void cancel_resting(detail::SymState&, std::uint32_t idx, CancelReason, EventSink&);
    void modify(const ModifyOrder&, EventSink&);
    void set_phase(const SetPhase&, EventSink&);
    // engine_stops.cpp
    std::pair<Px, OrderId> stop_key(std::uint32_t idx) const;
    void collect_stops(detail::SymState&);
    void drain_stops(detail::SymState&, int& budget, EventSink&);
    // engine_peg.cpp
    Px reference_px(const detail::SymState&, Side) const;
    Px peg_target(const detail::SymState&, Side, PegRef, Px offset) const;
    bool reprice_pegs(detail::SymState&, EventSink&);
    // engine_auction.cpp
    UncrossResult indicative(detail::SymState&);
    void auction_event(detail::SymState&, Event::Kind, const UncrossResult&, EventSink&);
    void uncross(detail::SymState&, Phase to, EventSink&);
};

}  // namespace meridian::exchange
