// ReplayVenue: ITCH file -> L3BookBuilder (market) + virtual strategy orders filled by a queue model.
//
// Ordering rule: all market messages of a timestamp are applied before any strategy-side event of that timestamp
// (a strategy order arriving at t sees the book after every message stamped t). Market data is delivered per
// timestamp group, as one snapshot of the book after the group.
#include "meridian/backtest/replay_venue.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <unordered_map>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/l3_book.hpp"
#include "venue_core.hpp"

namespace meridian::backtest {
using namespace detail;
namespace ex = meridian::exchange;

struct ReplayVenue::Impl final : Core, feed::Handler {
    struct Ref {
        std::uint32_t px4, shares;
        std::uint8_t side;  // 0 bid, 1 ask
        std::uint64_t idx;  // arrival index: what was added before our order is "ahead" of it
    };
    struct VOrder {
        ClientOrderId cl;
        OrderId oid;
        Side side;
        Px px;
        std::uint32_t px4;
        Qty rem;
        std::int64_t front;
        std::uint64_t wm;  // arrival index at the time we joined
    };

    Impl(const RunConfig& cfg, std::uint16_t locate, Strategy& s, LatencyModel& lat, const QueueModelConfig& qc)
        : Core(cfg, s, lat, cfg.end), locate_(locate), sym_(static_cast<SymbolId>(locate - 1)), tick_(cfg.tick_px4),
          end_(cfg.end), start_(cfg.start), qm_(make_queue_model(qc)),
          qrng_(core::make_stream(cfg.seed, 0, core::RngPurpose::QueueModel)) {
        if (locate == 0) throw std::invalid_argument("run_replay: locate must be >= 1");
        if (tick_ < 1) throw std::invalid_argument("run_replay: tick_px4 must be >= 1");
        if (cfg.end < cfg.start) throw std::invalid_argument("run_replay: end before start");
    }

    BacktestResult run(const std::string& path) {
        feed::ItchFileReader rd(path);
        std::span<const std::byte> msg;
        while (!stop_ && rd.next(msg)) feed::decode_one(msg, *this);
        flush_group();
        if (!started_) {
            started_ = true;
            begin(start_);
        }
        process_q(end_, true);
        core::StateHasher h;
        h.u64(book_.state_hash());
        h.u64(live_.size());
        h.u64(match_seq_);
        return finish(h.digest());
    }

    std::int64_t front_of(ClientOrderId cl) const {
        for (const VOrder& o : live_)
            if (o.cl == cl) return o.front;
        return -1;
    }

    // ---------------------------------------------------------------- market side
    bool tick(Ts t) {
        if (stop_) return false;
        if (t > end_) {
            flush_group();
            stop_ = true;
            return false;
        }
        if (t > cur_ts_) {
            flush_group();
            if (!started_ && t >= start_) {
                started_ = true;
                begin(start_);
            }
            process_q(t, false);
            cur_ts_ = t;
        }
        return true;
    }

    void flush_group() {
        if (started_ && (changed_ || !grp_trades_.empty())) {
            std::array<ex::Level, kMaxSnapLevels> b, a;
            const auto n = static_cast<std::size_t>(cfg().snapshot_levels);
            const int nb = book_.depth(locate_, Side::Buy, std::span<ex::Level>(b.data(), n));
            const int na = book_.depth(locate_, Side::Sell, std::span<ex::Level>(a.data(), n));
            for (int i = 0; i < nb; ++i) b[static_cast<std::size_t>(i)].px /= tick_;
            for (int i = 0; i < na; ++i) a[static_cast<std::size_t>(i)].px /= tick_;
            BookSnapshot snap;
            snap.assign(std::span<const ex::Level>(b.data(), static_cast<std::size_t>(nb)),
                        std::span<const ex::Level>(a.data(), static_cast<std::size_t>(na)), last_px_,
                        state_ == 'T' ? ex::Phase::Continuous : ex::Phase::Halted);
            md_publish(cur_ts_, sym_, &snap, std::move(grp_trades_));
        }
        grp_trades_.clear();
        changed_ = false;
    }

    void add_ref(std::uint64_t ref, char side, std::uint32_t shares, std::uint32_t px4) {
        const std::uint8_t s = side == 'B' ? 0 : 1;
        refs_[ref] = Ref{px4, shares, s, ++arrival_idx_};
        lvl_[s][px4] += shares;
        changed_ = true;
    }
    // Removes `qty` of a ref from the mirror (and its level); `dead` erases the ref.
    void reduce_ref(std::unordered_map<std::uint64_t, Ref>::iterator it, std::uint32_t qty) {
        Ref& r = it->second;
        auto lv = lvl_[r.side].find(r.px4);
        if (lv != lvl_[r.side].end()) {
            lv->second -= qty;
            if (lv->second <= 0) lvl_[r.side].erase(lv);
        }
        r.shares -= qty;
        if (r.shares == 0) refs_.erase(it);
        changed_ = true;
    }
    std::int64_t level_qty(std::uint8_t side, std::uint32_t px4) const {
        const auto it = lvl_[side].find(px4);
        return it == lvl_[side].end() ? 0 : it->second;
    }
    void clamp_fronts(std::uint8_t side, std::uint32_t px4) {
        const std::int64_t q = level_qty(side, px4);
        for (VOrder& o : live_)
            if (static_cast<std::uint8_t>(o.side) == side && o.px4 == px4) o.front = std::min(o.front, q);
    }

    // A resting order (side, px4) was executed for `qty`.
    void trade_at(std::uint8_t side, std::uint32_t px4, std::uint32_t qty) {
        ex::Trade t;
        t.match_seq = match_seq_++, t.sym = sym_, t.px = static_cast<Px>(px4) / tick_, t.qty = qty;
        t.taker_side = side == 0 ? Side::Sell : Side::Buy;
        grp_trades_.push_back(t);
        last_px_ = t.px;
        for (std::size_t i = 0; i < live_.size();) {
            VOrder& o = live_[i];
            bool gone = false;
            if (static_cast<std::uint8_t>(o.side) == side) {
                if (o.px4 == px4) {
                    qm_->on_trade_at_level(o.front, qty);
                    if (o.front < 0) {
                        const Qty q = std::min<Qty>(o.rem, -o.front);
                        o.front = 0;
                        gone = fill_own(o, q);
                    }
                } else if ((side == 0 && o.px4 > px4) || (side == 1 && o.px4 < px4)) {
                    gone = fill_own(o, o.rem);  // the trade went through our price
                }
            }
            if (gone) live_.erase(live_.begin() + static_cast<std::ptrdiff_t>(i));
            else ++i;
        }
    }
    bool fill_own(VOrder& o, Qty q) {
        o.rem -= q;
        fill(cur_ts_, sym_, o.cl, o.oid, o.side, o.px, q, true, o.rem == 0);
        return o.rem == 0;
    }
    // `dec` shares of a ref (arrival index `idx`) at (side, px4) were cancelled; call BEFORE reduce_ref.
    void decrease_at(std::uint8_t side, std::uint32_t px4, std::uint32_t dec, std::uint64_t idx) {
        const std::int64_t before = level_qty(side, px4);
        for (VOrder& o : live_) {
            if (static_cast<std::uint8_t>(o.side) != side || o.px4 != px4) continue;
            if (qm_->exact_l3()) {
                if (idx <= o.wm) qm_->on_level_decrease(o.front, 0, dec, qrng_);
            } else {
                qm_->on_level_decrease(o.front, std::max<std::int64_t>(0, before - o.front), dec, qrng_);
            }
        }
    }

    bool mine(const feed::Header& h) const { return h.locate == locate_; }

    void on_add(const feed::AddOrder& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        add_ref(m.ref, m.side, m.shares, m.px4);
        book_.on_add(m);
    }
    void on_add_mpid(const feed::AddOrderMpid& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        add_ref(m.ref, m.side, m.shares, m.px4);
        book_.on_add_mpid(m);
    }
    void executed(std::uint64_t ref, std::uint32_t shares) {
        const auto it = refs_.find(ref);
        if (it == refs_.end()) return;
        const Ref r = it->second;
        const std::uint32_t q = std::min(shares, r.shares);
        reduce_ref(it, q);
        trade_at(r.side, r.px4, q);
        clamp_fronts(r.side, r.px4);
    }
    void on_executed(const feed::OrderExecuted& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        executed(m.ref, m.shares);
        book_.on_executed(m);
    }
    void on_executed_price(const feed::OrderExecutedPrice& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        executed(m.ref, m.shares);
        book_.on_executed_price(m);
    }
    void removed(std::uint64_t ref, std::uint32_t shares) {
        const auto it = refs_.find(ref);
        if (it == refs_.end()) return;
        const Ref r = it->second;
        const std::uint32_t q = std::min(shares, r.shares);
        decrease_at(r.side, r.px4, q, r.idx);
        reduce_ref(it, q);
        clamp_fronts(r.side, r.px4);
    }
    void on_cancel(const feed::OrderCancel& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        removed(m.ref, m.shares);
        book_.on_cancel(m);
    }
    void on_delete(const feed::OrderDelete& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        if (const auto it = refs_.find(m.ref); it != refs_.end()) removed(m.ref, it->second.shares);
        book_.on_delete(m);
    }
    void on_replace(const feed::OrderReplace& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        char side = 'B';
        if (const auto it = refs_.find(m.orig_ref); it != refs_.end()) {
            side = it->second.side == 0 ? 'B' : 'S';
            removed(m.orig_ref, it->second.shares);
            add_ref(m.new_ref, side, m.shares, m.px4);
        }
        book_.on_replace(m);
    }
    void on_trading_action(const feed::TradingAction& m) override {
        if (!mine(m.h) || !tick(static_cast<Ts>(m.h.ts_ns))) return;
        state_ = m.trading_state;
        changed_ = true;
    }

    // ---------------------------------------------------------------- strategy side
    double mark(SymbolId) override {
        const Px bid = book_.best_bid(locate_), ask = book_.best_ask(locate_);
        const auto t = static_cast<double>(tick_);
        if (bid != kNoPx && ask != kNoPx) mark_ = 0.5 * (static_cast<double>(bid) + static_cast<double>(ask)) / t;
        else if (bid != kNoPx) mark_ = static_cast<double>(bid) / t;
        else if (ask != kNoPx) mark_ = static_cast<double>(ask) / t;
        return mark_;
    }

    void on_arrival(const Outbound& o) override {
        switch (o.kind) {
            case Outbound::Kind::New: place(o.n, o.cl, 0); break;
            case Outbound::Kind::Cancel: cancel_virtual(o.cl); break;
            case Outbound::Kind::Modify: modify_virtual(o.cl, o.px, o.qty); break;
        }
    }
    std::size_t find_live(ClientOrderId cl) const {
        for (std::size_t i = 0; i < live_.size(); ++i)
            if (live_[i].cl == cl) return i;
        return live_.size();
    }
    void cancel_virtual(ClientOrderId cl) {
        const std::size_t i = find_live(cl);
        if (i == live_.size()) return respond_reject(now_, sym_, cl, ex::Reject::UnknownOrder);
        const OrderId oid = live_[i].oid;
        live_.erase(live_.begin() + static_cast<std::ptrdiff_t>(i));
        respond_cancel(now_, sym_, cl, oid);
    }
    void modify_virtual(ClientOrderId cl, Px px, Qty qty) {
        const std::size_t i = find_live(cl);
        if (i == live_.size()) return respond_reject(now_, sym_, cl, ex::Reject::UnknownOrder);
        if (qty <= 0) return cancel_virtual(cl);
        if (px < 1) return respond_reject(now_, sym_, cl, ex::Reject::BadPx);
        VOrder o = live_[i];
        if (px == o.px && qty <= o.rem) {  // shrink in place keeps priority
            live_[i].rem = qty;
            return respond_ack(now_, sym_, cl, o.oid);
        }
        live_.erase(live_.begin() + static_cast<std::ptrdiff_t>(i));  // anything else loses priority
        ex::NewOrder n;
        n.sym = sym_, n.side = o.side, n.px = px, n.qty = qty, n.tif = ex::Tif::Gtc;
        place(n, cl, o.oid);
    }

    // Takes liquidity from the displayed opposite side without consuming it (no impact). Returns the unfilled rest.
    Qty take(const ex::NewOrder& n, std::uint32_t limit4, ClientOrderId cl, OrderId oid, Qty want, bool dry) {
        std::array<ex::Level, 64> lv;
        const Side opp = opposite(n.side);
        const int k = book_.depth(locate_, opp, std::span<ex::Level>(lv.data(), lv.size()));
        Qty rem = want;
        for (int i = 0; i < k && rem > 0; ++i) {
            const ex::Level& l = lv[static_cast<std::size_t>(i)];
            const bool ok = n.type == ex::OrdType::Market ||
                            (n.side == Side::Buy ? l.px <= static_cast<Px>(limit4) : l.px >= static_cast<Px>(limit4));
            if (!ok) break;
            const Qty q = std::min(rem, l.qty);
            rem -= q;
            if (!dry) fill(now_, sym_, cl, oid, n.side, l.px / tick_, q, false, rem == 0);
        }
        return rem;
    }

    void place(const ex::NewOrder& n, ClientOrderId cl, OrderId reuse) {
        using R = ex::Reject;
        const bool market = n.type == ex::OrdType::Market;
        R bad = R::None;
        if (n.sym != sym_) bad = R::UnknownSymbol;
        else if (n.qty < 1) bad = R::BadQty;
        else if (n.type != ex::OrdType::Limit && !market) bad = R::Unsupported;
        else if (n.tif == ex::Tif::AtOpen || n.tif == ex::Tif::AtClose) bad = R::Unsupported;
        else if (state_ != 'T') bad = R::WrongPhase;
        else if (!market && n.px < 1) bad = R::BadPx;
        else if ((n.flags & ex::kPostOnly) && (market || n.tif == ex::Tif::Ioc || n.tif == ex::Tif::Fok)) bad = R::BadTifForType;
        if (bad != R::None) return respond_reject(now_, n.sym, cl, bad);

        const auto px4 = static_cast<std::uint32_t>(market ? 0 : n.px * tick_);
        const Px opp = n.side == Side::Buy ? book_.best_ask(locate_) : book_.best_bid(locate_);
        const bool crosses = opp != kNoPx && (market || (n.side == Side::Buy ? static_cast<Px>(px4) >= opp : static_cast<Px>(px4) <= opp));
        if (crosses && (n.flags & ex::kPostOnly)) return respond_reject(now_, sym_, cl, R::PostOnlyWouldCross);
        if (n.tif == ex::Tif::Fok && take(n, px4, cl, 0, n.qty, true) > 0)
            return respond_reject(now_, sym_, cl, R::FokNotFillable);

        const OrderId oid = reuse != 0 ? reuse : next_oid_++;
        if (reuse == 0) bind_order(cl, oid);
        respond_ack(now_, sym_, cl, oid);
        Qty rem = n.qty;
        if (crosses) rem = take(n, px4, cl, oid, rem, false);
        if (rem == 0) return;
        if (market || n.tif == ex::Tif::Ioc || n.tif == ex::Tif::Fok) return respond_cancel(now_, sym_, cl, oid);
        VOrder v{cl, oid, n.side, n.px, px4, rem, 0, arrival_idx_};
        const auto side = static_cast<std::uint8_t>(n.side);
        qm_->on_new(v.front, level_qty(side, px4));
        live_.push_back(v);
    }

    // ---------------------------------------------------------------- state
    std::uint16_t locate_;
    SymbolId sym_;
    Px tick_;
    Ts end_, start_;
    feed::L3BookBuilder book_;
    std::unordered_map<std::uint64_t, Ref> refs_;  // lookup only
    std::map<std::uint32_t, std::int64_t> lvl_[2];
    std::uint64_t arrival_idx_ = 0, match_seq_ = 1;
    std::vector<VOrder> live_;
    std::unique_ptr<QueueModel> qm_;
    qc::RngStream qrng_;
    Ts cur_ts_ = -1;
    bool started_ = false, stop_ = false, changed_ = false;
    char state_ = 'T';
    Px last_px_ = kNoPx;
    double mark_ = 0.0;
    OrderId next_oid_ = 1;
    std::vector<ex::Trade> grp_trades_;
};

ReplayVenue::ReplayVenue(const RunConfig& cfg, std::uint16_t locate, Strategy& s, LatencyModel& lat,
                         const QueueModelConfig& q)
    : impl_(std::make_unique<Impl>(cfg, locate, s, lat, q)) {}
ReplayVenue::~ReplayVenue() = default;
BacktestResult ReplayVenue::run(const std::string& path) { return impl_->run(path); }
std::int64_t ReplayVenue::queue_front(ClientOrderId cl) const { return impl_->front_of(cl); }

BacktestResult run_replay(const RunConfig& cfg, const std::string& itch_path, std::uint16_t locate, Strategy& s,
                          LatencyModel& lat, const QueueModelConfig& q) {
    ReplayVenue v(cfg, locate, s, lat, q);
    return v.run(itch_path);
}

}  // namespace meridian::backtest
