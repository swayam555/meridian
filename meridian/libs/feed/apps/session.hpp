// A seeded random engine session published as ITCH, and the engine-vs-rebuilt-book comparison. Shared by the L3
// consistency tests, the corpus / fuzz seeds, the bench and mer_itch_tool.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/feed/l3_book.hpp"
#include "meridian/feed/publisher.hpp"

namespace meridian::feed::session {

inline std::vector<exchange::SymbolSpec> specs() {
    std::vector<exchange::SymbolSpec> v(3);
    const char* names[3] = {"AAPL", "MSFT", "MERIDIAN"};
    for (int i = 0; i < 3; ++i) {
        v[i].id = static_cast<SymbolId>(i + 1);
        v[i].name = names[i];
        v[i].tick_px4 = i == 2 ? 2500 : 100;
        v[i].min_px = 1, v[i].max_px = 200, v[i].ref_px = 100;
    }
    v[1].max_sweep_levels = 3;
    v[1].max_stop_cascade = 2;  // exercises the carry-over of triggered stops
    v[2].lot = 5, v[2].max_order_qty = 500;
    return v;
}

struct Live {
    OrderId id;
    OwnerId owner;
    SymbolId sym;
};

class Generator {
  public:
    explicit Generator(std::uint64_t seed) : r_(core::make_stream(seed, 0, core::RngPurpose::TestData)) {}

    // `live` are the orders still alive in `e`; used to aim cancels and modifies.
    exchange::Command next(Ts ts, const exchange::Engine& e, const std::vector<Live>& live) {
        using namespace exchange;
        Command c;
        c.ts = ts;
        const int k = static_cast<int>(u(0, 99));
        const auto n_live = static_cast<std::int64_t>(live.size());
        // Cancels dominate once the book is large, so the session stays at a few hundred resting orders.
        const int add_below = n_live > 250 ? 25 : 55;
        if (u(0, 999) < 25) return phase_change(c, e);
        if (k < add_below || n_live == 0) return new_order(c, e);
        const Live& t = live[static_cast<std::size_t>(u(0, n_live - 1))];
        const auto info = e.order(t.id);
        const OwnerId owner = u(0, 99) < 97 ? t.owner : static_cast<OwnerId>(u(1, 5));
        if (k < 75) {
            c.kind = Command::Kind::Cancel;
            c.c = {t.sym, owner, t.id};
            return c;
        }
        c.kind = Command::Kind::Modify;
        const Qty lot = t.sym == 3 ? 5 : 1;
        const Qty have = info ? info->leaves : lot;
        const Px px = info && info->px != kNoPx ? info->px : 100;
        const int how = static_cast<int>(u(0, 99));
        if (how < 40) c.m = {t.sym, owner, t.id, px, std::max<Qty>(lot, u(1, std::max<Qty>(1, have / lot)) * lot)};
        else if (how < 55) c.m = {t.sym, owner, t.id, px, have + lot * u(0, 10)};       // same price, qty up or equal
        else if (how < 95) c.m = {t.sym, owner, t.id, px + u(-4, 4), lot * u(1, 20)};  // may cross
        else c.m = {t.sym, owner, t.id, px, 0};                                        // cancel by modify
        return c;
    }

  private:
    std::int64_t u(std::int64_t a, std::int64_t b) { return r_.uniform_int(a, b); }

    // Walks each symbol through PreOpen -> OpeningAuction -> Continuous -> PreClose -> ClosingAuction -> Closed. The
    // collecting phases are left quickly, Continuous rarely, with an occasional jump to any phase (halts included).
    exchange::Command& phase_change(exchange::Command& c, const exchange::Engine& e) {
        using exchange::Phase;
        c.kind = exchange::Command::Kind::Phase;
        c.p.sym = static_cast<SymbolId>(u(1, 3));
        const Phase now = e.book(c.p.sym).phase();
        Phase next = Phase::Continuous;
        switch (now) {
            case Phase::Closed: next = Phase::PreOpen; break;
            case Phase::PreOpen: next = Phase::OpeningAuction; break;
            case Phase::OpeningAuction: next = Phase::Continuous; break;
            case Phase::Continuous: next = u(0, 9) == 0 ? Phase::PreClose : Phase::Continuous; break;
            case Phase::PreClose: next = Phase::ClosingAuction; break;
            case Phase::ClosingAuction: next = Phase::Closed; break;
            case Phase::Halted: next = Phase::Continuous; break;
        }
        if (u(0, 99) < 5) next = static_cast<Phase>(u(0, 6));
        c.p.phase = next;
        return c;
    }

    exchange::Command& new_order(exchange::Command& c, const exchange::Engine& e) {
        using namespace exchange;
        NewOrder& n = c.n;
        n.sym = static_cast<SymbolId>(u(1, 3));
        n.owner = static_cast<OwnerId>(u(1, 5));
        n.cl_id = ++cl_;
        n.side = u(0, 1) ? Side::Sell : Side::Buy;
        n.qty = (n.sym == 3 ? 5 : 1) * u(1, 20);
        const int t = static_cast<int>(u(0, 99));
        n.tif = t < 60 ? Tif::Day : t < 75 ? Tif::Gtc : t < 90 ? Tif::Ioc : Tif::Fok;
        if (u(0, 99) < 8) {
            n.type = OrdType::Market;
        } else {
            // Mostly passive: a buy is centred just below the mid, a sell just above, with some marketable overlap.
            const Px off = u(-3, 8);
            n.px = n.side == Side::Buy ? 100 - off : 100 + off;
            if ((n.tif == Tif::Day || n.tif == Tif::Gtc) && u(0, 99) < 6) n.flags = kPostOnly;
        }
        n.stp_group = u(0, 99) < 60 ? 0 : static_cast<std::uint32_t>(u(1, 3));
        n.stp = static_cast<StpMode>(u(0, 4));
        special(n, e);
        return c;
    }

    // Turns part of the plain flow into icebergs, stops, pegs and auction-only orders.
    void special(exchange::NewOrder& n, const exchange::Engine& e) {
        using namespace exchange;
        const Qty lot = n.sym == 3 ? 5 : 1;
        const bool day = n.tif == Tif::Day || n.tif == Tif::Gtc;
        const Phase ph = e.book(n.sym).phase();
        const int what = static_cast<int>(u(0, 99));
        if (what < 12 && day && n.type == OrdType::Limit) {  // iceberg
            n.qty = lot * u(8, 60);
            n.display_qty = lot * u(1, 6);
        } else if (what < 22) {  // stop or stop-limit around the last trade
            const Px last = e.book(n.sym).last_trade_px();
            n.type = n.type == OrdType::Market ? OrdType::Stop : OrdType::StopLimit;
            n.stop_px = (last == kNoPx ? 100 : last) + (n.side == Side::Buy ? u(0, 3) : -u(0, 3));
            n.tif = Tif::Day, n.flags = 0;
            if (n.type == OrdType::StopLimit && u(0, 99) < 25) n.qty = lot * u(8, 40), n.display_qty = lot * u(1, 5);
        } else if (what < 32) {  // peg
            n.type = OrdType::Peg, n.px = kNoPx, n.tif = Tif::Day, n.flags = 0;
            n.peg = static_cast<PegRef>(u(1, 3));
            n.peg_offset = u(-2, 1);
        } else if (what < 62 && ph != Phase::Continuous) {  // auction-only orders in their phases
            n.tif = ph == Phase::PreOpen || ph == Phase::OpeningAuction ? Tif::AtOpen : Tif::AtClose;
            n.flags = 0;
        }
    }

    qc::RngStream r_;
    std::uint64_t cl_ = 0;
};

// Drives engine + publisher. `live` holds every order the engine still knows.
class Session {
  public:
    Session(std::uint64_t seed, ItchPublisher::Output out)
        : engine(exchange::EngineConfig{1u << 14}), pub(specs(), std::move(out)), gen_(seed) {
        for (const auto& s : specs()) engine.add_symbol(s);
        pub.start_of_day(0);
    }
    void step() {
        ts_ += 1000;
        const exchange::Command c = gen_.next(ts_, engine, live);
        Tee tee{pub, *this};
        const OrderId id = engine.submit(c, tee);
        pub.end_of_command();
        if (id != 0) live.push_back({id, c.n.owner, c.n.sym});
        std::erase_if(live, [&](const Live& l) { return !engine.order(l.id).has_value(); });
    }
    void finish() { pub.end_of_day(ts_ + 1000); }

    exchange::Engine engine;
    ItchPublisher pub;
    std::vector<Live> live;
    std::uint64_t trades = 0, auction_trades = 0;
    std::array<std::uint64_t, 11> kinds{};  // events by Event::Kind

  private:
    struct Tee final : exchange::EventSink {
        Tee(ItchPublisher& p, Session& s) : pub(p), session(s) {}
        ItchPublisher& pub;
        Session& session;
        void on_event(const exchange::Event& e) override {
            ++session.kinds[static_cast<std::size_t>(e.kind)];
            if (e.kind == exchange::Event::Kind::Trade) ++session.trades, session.auction_trades += e.trade.auction;
            pub.on_event(e);
        }
    };
    Generator gen_;
    Ts ts_ = 0;
};

// Fingerprint of the visible book, comparable between the engine (ticks) and the rebuilt book (px4).
inline std::uint64_t engine_visible_hash(const exchange::Engine& e) {
    core::StateHasher h;
    std::vector<exchange::Level> lv(512);
    for (const auto& s : specs()) {
        for (const Side sd : {Side::Buy, Side::Sell}) {
            const int n = e.book(s.id).depth(sd, lv);
            h.u32(static_cast<std::uint32_t>(n));
            for (int i = 0; i < n; ++i) h.i64(lv[i].px * s.tick_px4), h.i64(lv[i].qty), h.u32(lv[i].orders);
        }
    }
    return h.digest();
}
inline std::uint64_t rebuilt_visible_hash(const L3BookBuilder& b) {
    core::StateHasher h;
    std::vector<exchange::Level> lv(512);
    for (const auto& s : specs()) {
        for (const Side sd : {Side::Buy, Side::Sell}) {
            const int n = b.depth(static_cast<std::uint16_t>(s.id + 1), sd, lv);
            h.u32(static_cast<std::uint32_t>(n));
            for (int i = 0; i < n; ++i) h.i64(lv[i].px), h.i64(lv[i].qty), h.u32(lv[i].orders);
        }
    }
    return h.digest();
}

// Depth at every level of every symbol. Returns "" or the first difference.
inline std::string compare_depth(const exchange::Engine& e, const L3BookBuilder& b) {
    std::vector<exchange::Level> a(256), r(256);
    for (const auto& s : specs()) {
        const auto locate = static_cast<std::uint16_t>(s.id + 1);
        for (const Side sd : {Side::Buy, Side::Sell}) {
            const int na = e.book(s.id).depth(sd, a), nb = b.depth(locate, sd, r);
            const std::string where = "sym " + std::to_string(s.id) + (sd == Side::Buy ? " bids" : " asks");
            if (na != nb) return where + ": engine " + std::to_string(na) + " levels, rebuilt " + std::to_string(nb);
            for (int i = 0; i < na; ++i) {
                if (a[i].px * s.tick_px4 != r[i].px || a[i].qty != r[i].qty || a[i].orders != r[i].orders)
                    return where + " level " + std::to_string(i) + ": engine " + std::to_string(a[i].qty) + "x" +
                           std::to_string(a[i].orders) + "@" + std::to_string(a[i].px) + " rebuilt " +
                           std::to_string(r[i].qty) + "x" + std::to_string(r[i].orders) + "@" + std::to_string(r[i].px) +
                           "(px4)";
            }
        }
    }
    return {};
}

// Reference presence, displayed shares and queue position of one order.
inline std::string compare_order(const Session& s, const L3BookBuilder& b, const Live& l) {
    const auto info = s.engine.order(l.id);
    const std::uint64_t ref = s.pub.ref_of(l.id);
    const bool displayed = info && info->resting && info->px != kNoPx;
    const std::string who = "order " + std::to_string(l.id) + ": ";
    if (displayed != (ref != 0)) return who + (displayed ? "displayed but unpublished" : "published but not displayed");
    if (!displayed) return {};
    const Qty visible = info->display;
    if (static_cast<Qty>(b.shares(ref)) != visible)
        return who + "shares " + std::to_string(b.shares(ref)) + " != " + std::to_string(visible);
    const std::int64_t ea = s.engine.book(l.sym).queue_ahead(l.id), ra = b.queue_ahead(ref);
    if (ea != ra) return who + "queue_ahead engine " + std::to_string(ea) + " rebuilt " + std::to_string(ra);
    return {};
}

}  // namespace meridian::feed::session
