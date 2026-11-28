#include "meridian/feed/publisher.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace meridian::feed {

// Event fields used (ARCHITECTURE 6.4 plus the engine's conventions, all covered by the L3 consistency tests):
//   Accepted / StopTriggered : qty = total quantity, leaves = what can be displayed (0 for a stop or an unpriceable
//                              peg, the slice size for an iceberg)
//   Replaced                 : qty = new total, leaves = what is displayed afterwards (0 for a parked peg)
//   Trade                    : leaves = taker's total remaining; maker / taker done flags
//   Cancelled                : leaves = total remaining (> 0 only for an STP decrement, where qty left the display)
//   PegRepriced              : px = new price, kNoPx when parked; qty = total
//   IcebergRefill            : qty = new slice, leaves = total remaining
using exchange::Event;
using Kind = exchange::Event::Kind;

namespace {
constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
std::uint32_t u32(Qty q) { return static_cast<std::uint32_t>(std::clamp<Qty>(q, 0, static_cast<Qty>(kMaxU32))); }
char side_char(Side s) { return s == Side::Buy ? 'B' : 'S'; }
}  // namespace

ItchPublisher::ItchPublisher(const std::vector<exchange::SymbolSpec>& specs, Output out, PublisherConfig cfg)
    : out_(std::move(out)), cfg_(cfg) {
    for (const auto& s : specs) {
        const auto bad = [&](const char* why) {
            throw std::invalid_argument("feed: symbol " + std::to_string(s.id) + ": " + why);
        };
        if (s.id == 0xFFFF) bad("locate overflows");
        if (s.name.size() > 8) bad("name longer than 8 characters");
        if (s.tick_px4 <= 0 || s.min_px < 0 || s.max_px < s.min_px) bad("needs tick_px4 > 0 and 0 <= min_px <= max_px");
        if (static_cast<std::uint64_t>(s.max_px) > kMaxU32 / static_cast<std::uint64_t>(s.tick_px4))
            bad("max_px * tick_px4 does not fit in a u32 price");
        if (s.max_order_qty < 0 || static_cast<std::uint64_t>(s.max_order_qty) > kMaxU32)
            bad("max_order_qty does not fit in u32 shares");
        if (sym(s.id)) bad("duplicate id");
        if (sym_idx_.size() <= s.id) sym_idx_.resize(static_cast<std::size_t>(s.id) + 1, -1);
        Sym m{{}, static_cast<std::uint16_t>(s.id + 1), s.tick_px4, 'H'};
        std::memset(m.stock, ' ', sizeof m.stock);
        if (!s.name.empty()) std::memcpy(m.stock, s.name.data(), s.name.size());
        sym_idx_[s.id] = static_cast<std::int32_t>(syms_.size());
        syms_.push_back(m);
    }
}

ItchPublisher::Sym* ItchPublisher::sym(SymbolId s) {
    return s < sym_idx_.size() && sym_idx_[s] >= 0 ? &syms_[static_cast<std::size_t>(sym_idx_[s])] : nullptr;
}

std::uint32_t ItchPublisher::px4(const Sym& s, Px p) const {
    return p == kNoPx || p < 0 ? 0 : u32(p * s.tick_px4);  // 0 = no price
}

template <class M>
void ItchPublisher::send(M& m, const Sym& s, Ts ts) {
    m.h.locate = s.locate;
    m.h.ts_ns = static_cast<std::uint64_t>(ts) + cfg_.ts_offset_ns;
    std::array<std::byte, kMaxMessageBytes> buf;
    const std::size_t n = encode(m, buf);
    ++messages_;
    out_(std::span<const std::byte>(buf.data(), n));
}

std::uint64_t ItchPublisher::ref_of(OrderId id) const {
    const auto it = orders_.find(id);
    return it == orders_.end() ? 0 : it->second.ref;
}

void ItchPublisher::add(const Sym& s, Order& o, Px px, Qty shown) {
    AddOrder m;
    m.ref = o.ref = next_ref_++;
    m.side = side_char(o.side);
    m.shares = u32(shown);
    std::memcpy(m.stock, s.stock, 8);
    m.px4 = px4(s, px);
    o.px = px, o.shown = shown;
    send(m, s, now_);
}

void ItchPublisher::remove(const Sym& s, Order& o) {
    if (o.ref == 0) return;
    OrderDelete m;
    m.ref = o.ref;
    o.ref = 0, o.shown = 0;
    send(m, s, now_);
}

void ItchPublisher::execute(const Sym& s, Order& o, Qty q, Seq match) {
    const Qty n = std::min(q, o.shown);
    if (o.ref == 0 || n <= 0) return;
    OrderExecuted m;
    m.ref = o.ref, m.shares = u32(n), m.match = match;
    o.shown -= n;
    if (o.shown == 0) o.ref = 0;  // an execution to zero removes the order: no D follows
    send(m, s, now_);
}

void ItchPublisher::shrink(const Sym& s, Order& o, Qty shown) {
    if (o.ref == 0 || shown >= o.shown) return;
    if (shown <= 0) return remove(s, o);
    OrderCancel m;
    m.ref = o.ref, m.shares = u32(o.shown - shown);
    o.shown = shown;
    send(m, s, now_);
}

// Events an order's own matching produces; anything else means that matching is over.
bool ItchPublisher::part_of_matching(const Event& e) const {
    switch (e.kind) {
        case Kind::Trade: return !e.trade.auction && e.trade.taker == pending_;
        case Kind::Cancelled: return e.id == pending_ || e.cancel == exchange::CancelReason::Stp;
        case Kind::IcebergRefill: return e.id != pending_;  // a maker refilling in the middle of the sweep
        default: return false;
    }
}

void ItchPublisher::flush_pending() {
    if (pending_ == 0) return;
    const OrderId id = pending_;
    pending_ = 0;
    const auto it = orders_.find(id);
    if (it == orders_.end()) return;
    Order& o = it->second;
    const Sym& s = *sym(o.sym);

    const Px px = o.px;
    const Qty shown = o.slice > 0 ? std::min(o.slice, o.leaves) : o.leaves;
    // No price: a market order queued for an uncross, or a parked peg. Neither is displayed.
    if (px == kNoPx || shown <= 0) return remove(s, o);
    if (o.ref == 0) return add(s, o, px, shown);
    OrderReplace m;  // lost priority: new reference at the back of the (new) level
    m.orig_ref = o.ref;
    m.new_ref = o.ref = next_ref_++;
    m.shares = u32(shown);
    m.px4 = px4(s, px);
    o.px = px, o.shown = shown;
    send(m, s, now_);
}

void ItchPublisher::flush_cross() {
    if (cross_.shares == 0) return;
    const Sym& s = *sym(cross_.sym);
    CrossTrade m;
    m.shares = cross_.shares;
    std::memcpy(m.stock, s.stock, 8);
    m.px4 = px4(s, cross_.px);
    m.match = cross_.match;
    m.cross_type = s.cross_type;
    cross_ = {};
    send(m, s, now_);
}

void ItchPublisher::on_event(const Event& e) {
    // A refill happens between the fills of one uncross as well as between the fills of one sweep.
    if (e.kind != Kind::IcebergRefill && e.kind != Kind::Uncross && !(e.kind == Kind::Trade && e.trade.auction))
        flush_cross();
    if (pending_ != 0 && !part_of_matching(e)) flush_pending();
    now_ = e.ts;
    if (!sym(e.kind == Kind::Trade ? e.trade.sym : e.sym)) return;  // rejects for unknown symbols
    switch (e.kind) {
        case Kind::Accepted: return on_accepted(e);
        case Kind::Trade: return on_trade(e);
        case Kind::Cancelled: return on_cancelled(e);
        case Kind::Replaced: return on_replaced(e);
        case Kind::PegRepriced:
        case Kind::StopTriggered: return on_reentry(e);
        case Kind::IcebergRefill: return on_refill(e);
        case Kind::Imbalance: return on_imbalance(e);
        case Kind::PhaseChanged: return on_phase(e);
        case Kind::Rejected:
        case Kind::Uncross: return;  // the Q is built from the auction trades
    }
}

void ItchPublisher::end_of_command() {
    flush_cross();
    flush_pending();
}

void ItchPublisher::on_accepted(const Event& e) {
    const Qty slice = e.leaves > 0 && e.leaves < e.qty ? e.leaves : 0;
    orders_[e.id] = Order{e.sym, e.side, e.px, e.qty, slice, 0, 0};
    pending_ = e.leaves > 0 ? e.id : 0;  // leaves 0: a stop waiting for its trigger
}

void ItchPublisher::on_trade(const Event& e) {
    const exchange::Trade& t = e.trade;
    const Sym& s = *sym(t.sym);
    const auto side_of_trade = [&](OrderId id, bool done) {
        const auto it = orders_.find(id);
        if (it == orders_.end()) return;
        Order& o = it->second;
        execute(s, o, t.qty, t.match_seq);
        o.leaves -= t.qty;
        if (done || o.leaves <= 0) {
            remove(s, o);  // only if shares are somehow still displayed
            orders_.erase(it);
        }
    };
    if (t.auction) {  // both sides rested in the book, so both are executed against; one Q reports the volume
        if (cross_.shares == 0) cross_ = {t.sym, 0, t.match_seq, t.px};
        cross_.shares += static_cast<std::uint64_t>(t.qty);
        side_of_trade(t.maker, t.maker_done);
        side_of_trade(t.taker, t.taker_done);
        return;
    }
    side_of_trade(t.maker, t.maker_done);
    const auto it = orders_.find(t.taker);
    if (it == orders_.end()) return;
    it->second.leaves = e.leaves;  // the aggressor is never published; a replaced one still shows its old slice
    if (t.taker_done) {
        remove(s, it->second);
        orders_.erase(it);
        if (pending_ == t.taker) pending_ = 0;
    }
}

void ItchPublisher::on_cancelled(const Event& e) {
    const auto it = orders_.find(e.id);
    if (it == orders_.end()) return;
    Order& o = it->second;
    const Sym& s = *sym(o.sym);
    o.leaves = e.leaves;
    if (e.leaves <= 0) {
        remove(s, o);
        orders_.erase(it);
        if (pending_ == e.id) pending_ = 0;
        return;
    }
    if (pending_ == e.id) return;  // STP decrement of the aggressor
    shrink(s, o, o.shown - e.qty);
}

void ItchPublisher::on_replaced(const Event& e) {
    const auto it = orders_.find(e.id);
    if (it == orders_.end()) return;
    Order& o = it->second;
    // ARCHITECTURE 6.4 rule 5: same price and smaller total keeps priority; everything else loses it.
    if (o.ref != 0 && e.px == o.px && e.qty < o.leaves) {
        o.leaves = e.qty;
        return shrink(*sym(o.sym), o, e.leaves);  // an iceberg gives up its reserve first: possibly no message
    }
    o.px = e.px, o.leaves = e.qty;
    if (e.leaves > 0 && e.leaves < e.qty) o.slice = e.leaves;
    pending_ = e.id;
}

void ItchPublisher::on_reentry(const Event& e) {
    const auto [it, fresh] = orders_.try_emplace(e.id, Order{e.sym, e.side, e.px, e.qty, 0, 0, 0});
    Order& o = it->second;
    o.px = e.px, o.leaves = e.qty;
    if (e.kind == Kind::StopTriggered && e.leaves > 0 && e.leaves < e.qty) o.slice = e.leaves;  // iceberg stop-limit
    pending_ = e.id;
}

void ItchPublisher::on_refill(const Event& e) {
    const auto it = orders_.find(e.id);
    if (it == orders_.end()) return;
    Order& o = it->second;
    const Sym& s = *sym(o.sym);
    o.leaves = e.leaves;
    remove(s, o);  // normally a no-op: the old slice was executed to zero
    if (e.qty <= 0) return;
    o.slice = std::max(o.slice, e.qty);
    add(s, o, o.px, e.qty);
}

void ItchPublisher::on_imbalance(const Event& e) {
    const Sym& s = *sym(e.sym);
    Noii m;
    m.paired = static_cast<std::uint64_t>(std::max<Qty>(e.paired, 0));
    m.imbalance = static_cast<std::uint64_t>(std::max<Qty>(e.imbalance, 0));
    m.direction = e.imbalance == 0 ? 'N' : side_char(e.imb_side);
    std::memcpy(m.stock, s.stock, 8);
    m.far_px4 = m.near_px4 = m.ref_px4 = px4(s, e.ind_px);
    m.cross_type = s.cross_type;
    m.price_variation = ' ';
    send(m, s, now_);
}

void ItchPublisher::on_phase(const Event& e) {
    using exchange::Phase;
    Sym& s = *sym(e.sym);
    if (e.phase == Phase::PreOpen || e.phase == Phase::OpeningAuction) s.cross_type = 'O';
    else if (e.phase == Phase::PreClose || e.phase == Phase::ClosingAuction) s.cross_type = 'C';
    else if (e.phase == Phase::Halted) s.cross_type = 'H';
    TradingAction m;
    std::memcpy(m.stock, s.stock, 8);
    // T = trading, H = halted (also used for Closed), Q = quotation only (the order-collection phases).
    m.trading_state = e.phase == Phase::Continuous ? 'T' : e.phase == Phase::Halted || e.phase == Phase::Closed ? 'H' : 'Q';
    std::memset(m.reason, ' ', sizeof m.reason);
    send(m, s, now_);
}

void ItchPublisher::system(char code, Ts ts) {
    SystemEvent m;
    m.event_code = code;
    const Sym none{{}, 0, 1, 'H'};  // system events carry locate 0
    send(m, none, ts);
}

void ItchPublisher::start_of_day(Ts ts) {
    system('O', ts);
    for (const Sym& s : syms_) {
        StockDirectory m;
        std::memcpy(m.stock, s.stock, 8);
        m.market_category = 'Q', m.financial_status = 'N', m.round_lot_size = 1, m.round_lots_only = 'N';
        m.issue_classification = 'C', m.issue_subtype[0] = 'Z', m.issue_subtype[1] = ' ', m.authenticity = 'T';
        m.short_sale_threshold = 'N', m.ipo_flag = 'N', m.luld_tier = ' ', m.etp_flag = 'N', m.inverse = 'N';
        send(m, s, ts);
    }
    system('S', ts);
    system('Q', ts);
}

void ItchPublisher::end_of_day(Ts ts) {
    end_of_command();
    system('M', ts);
    system('E', ts);
    system('C', ts);
}

}  // namespace meridian::feed
