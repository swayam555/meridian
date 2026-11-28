// Seeded random command flow plus the Engine-vs-ReferenceEngine differential driver. Shared by the differential
// tests (D-1), the codec fuzz target and the mer_book CLI. 3 symbols, 5 owners, 3 STP groups, ~10% invalid commands.
// This flow stays in the Continuous phase with plain orders; full_flow.hpp covers every type and phase.
#pragma once
#include <array>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/exchange/invariants.hpp"
#include "meridian/exchange/reference_engine.hpp"

namespace meridian::exchange::flow {

// sym 1: lot 1; sym 2: lot 1 and max_sweep_levels 3 (exercises SweepLimit); sym 3: lot 5, range 50..150, max qty 100.
inline std::vector<SymbolSpec> specs() {
    std::vector<SymbolSpec> v(3);
    for (int i = 0; i < 3; ++i) {
        v[i].id = static_cast<SymbolId>(i + 1);
        v[i].name = "F" + std::to_string(i + 1);
        v[i].tick_px4 = 100, v[i].min_px = 1, v[i].max_px = 200, v[i].ref_px = 100;
    }
    v[1].max_sweep_levels = 3;
    v[2].lot = 5, v[2].min_px = 50, v[2].max_px = 150, v[2].max_order_qty = 100;
    return v;
}

class Flow {
  public:
    explicit Flow(std::uint64_t seed, std::uint64_t stream = 0) : r_(core::make_stream(seed, stream, core::RngPurpose::TestData)) {}

    Command next(Ts ts) {
        Command c;
        c.ts = ts;
        const int k = static_cast<int>(u(0, 99));
        const SymbolId sym = static_cast<SymbolId>(u(1, 3));
        const OwnerId owner = static_cast<OwnerId>(u(1, 5));
        if (k < 10) return invalid(c, sym, owner);
        if (k < 62 || k >= 96) return limit_or_market(c, sym, owner);
        if (k < 78) return cancel(c, sym, owner);
        if (k < 92) return modify(c, sym, owner);
        c.kind = Command::Kind::Phase;
        c.p.sym = sym, c.p.phase = Phase::Continuous;
        return c;
    }
    void observe(const Command& c, OrderId assigned) {
        if (assigned != 0) seen_.push_back({assigned, c.n.owner, c.n.sym});
        if (seen_.size() > 1000) seen_.erase(seen_.begin(), seen_.begin() + 700);  // pick() only looks at the last 300
    }
    const std::vector<std::array<std::uint64_t, 3>>& seen() const { return seen_; }

  private:
    std::int64_t u(std::int64_t a, std::int64_t b) { return r_.uniform_int(a, b); }
    static Qty lot(SymbolId s) { return s == 3 ? 5 : 1; }
    Px px() { return 100 + u(-8, 8); }

    Command& limit_or_market(Command& c, SymbolId sym, OwnerId owner) {
        NewOrder& n = c.n;
        n.sym = sym, n.owner = owner, n.cl_id = ++cl_, n.side = u(0, 1) ? Side::Sell : Side::Buy;
        n.qty = lot(sym) * u(1, 12);
        const int t = static_cast<int>(u(0, 99));
        n.tif = t < 45 ? Tif::Day : t < 60 ? Tif::Gtc : t < 80 ? Tif::Ioc : Tif::Fok;
        if (u(0, 99) < 12) n.type = OrdType::Market, n.px = kNoPx;
        else {
            n.type = OrdType::Limit, n.px = px();
            if ((n.tif == Tif::Day || n.tif == Tif::Gtc) && u(0, 99) < 8) n.flags = kPostOnly;
        }
        n.stp_group = u(0, 99) < 40 ? 0 : static_cast<std::uint32_t>(u(1, 3));
        n.stp = static_cast<StpMode>(u(0, 4));
        return c;
    }
    Command& invalid(Command& c, SymbolId sym, OwnerId owner) {
        limit_or_market(c, sym, owner);
        c.n.type = OrdType::Limit, c.n.px = px(), c.n.tif = Tif::Day, c.n.flags = 0;
        switch (u(0, 13)) {
            case 0: c.n.qty = 0; break;
            case 1: c.n.qty = -u(1, 9); break;
            case 2: c.n.qty = 1'000'000; break;
            case 3: c.n.px = kNoPx; break;
            case 4: c.n.px = u(0, 1) ? 0 : 5000; break;
            case 5: c.n.sym = 9; break;
            case 6: c.n.type = static_cast<OrdType>(u(2, 4)); break;
            case 7: c.n.type = OrdType::Peg, c.n.peg = PegRef::Primary, c.n.qty = 10, c.n.display_qty = 5; break;  // peg iceberg
            case 8: c.n.tif = u(0, 1) ? Tif::AtOpen : Tif::AtClose; break;
            case 9: c.n.sym = 3, c.n.qty = 3; break;  // not a multiple of the lot
            case 10: c.n.flags = kPostOnly, c.n.tif = Tif::Ioc; break;
            case 11: c.n.flags = 4; break;
            case 12: return cancel_bad(c, owner);
            default: c.kind = Command::Kind::Phase, c.p.sym = 9, c.p.phase = static_cast<Phase>(u(0, 6)); break;
        }
        return c;
    }
    Command& cancel_bad(Command& c, OwnerId owner) {
        c.kind = u(0, 1) ? Command::Kind::Cancel : Command::Kind::Modify;
        c.c = {static_cast<SymbolId>(u(1, 3)), owner, static_cast<OrderId>(1'000'000 + u(0, 5))};
        if (u(0, 9) == 0) c.c.id = u(0, 1) ? 0 : ~0ULL;  // reserved map keys
        c.m = {c.c.sym, owner, c.c.id, px(), 5};
        return c;
    }
    bool pick(std::array<std::uint64_t, 3>& out) {
        if (seen_.empty()) return false;
        const std::int64_t back = u(0, std::min<std::int64_t>(static_cast<std::int64_t>(seen_.size()) - 1, 299));
        out = seen_[seen_.size() - 1 - static_cast<std::size_t>(back)];
        return true;
    }
    Command& cancel(Command& c, SymbolId sym, OwnerId owner) {
        std::array<std::uint64_t, 3> s{};
        c.kind = Command::Kind::Cancel;
        if (!pick(s)) return cancel_bad(c, owner);
        c.c = {static_cast<SymbolId>(u(0, 99) < 95 ? s[2] : sym), static_cast<OwnerId>(u(0, 99) < 92 ? s[1] : owner), s[0]};
        return c;
    }
    Command& modify(Command& c, SymbolId sym, OwnerId owner) {
        std::array<std::uint64_t, 3> s{};
        c.kind = Command::Kind::Modify;
        if (!pick(s)) return cancel_bad(c, owner);
        const SymbolId so = static_cast<SymbolId>(s[2]);
        c.m = {static_cast<SymbolId>(u(0, 99) < 95 ? so : sym), static_cast<OwnerId>(u(0, 99) < 92 ? s[1] : owner), s[0],
               u(0, 99) < 45 ? px() : 100, lot(so) * u(0, 12)};
        if (u(0, 99) < 3) c.m.new_qty = u(0, 1) ? lot(so) * 100'000 : 1;
        return c;
    }

    qc::RngStream r_;
    std::uint64_t cl_ = 0;
    std::vector<std::array<std::uint64_t, 3>> seen_;  // {id, owner, sym}
};

struct Coverage {
    std::array<std::uint64_t, 11> kind{};
    std::array<std::uint64_t, 14> reject{};
    std::array<std::uint64_t, 7> cancel{};
    std::uint64_t commands = 0, events = 0;
};

inline std::string show(const Event& e) {
    std::ostringstream o;
    o << "{kind=" << static_cast<int>(e.kind) << " seq=" << e.seq << " sym=" << e.sym << " id=" << e.id << " owner=" << e.owner
      << " side=" << static_cast<int>(e.side) << " px=" << e.px << " qty=" << e.qty << " leaves=" << e.leaves
      << " reject=" << static_cast<int>(e.reject) << " cancel=" << static_cast<int>(e.cancel);
    if (e.kind == Event::Kind::Trade)
        o << " trade{taker=" << e.trade.taker << " maker=" << e.trade.maker << " px=" << e.trade.px << " qty=" << e.trade.qty
          << " mdone=" << e.trade.maker_done << " tdone=" << e.trade.taker_done << " mseq=" << e.trade.match_seq << "}";
    o << "}";
    return o.str();
}

// Differential run (D-1). Events and assigned ids are compared after every command; best prices of the touched
// symbol too. Every `full_every` commands (1 = every command) the depth (10 levels) of the touched symbol, its
// invariants and a few queue_ahead values are compared, and every 8*full_every commands all symbols plus state_hash.
// Returns an empty string on success, else a one-line description of the first mismatch.
template <class Gen>
inline std::string run_diff_with(Gen f, const std::vector<SymbolSpec>& symbols, std::uint64_t seed, std::int64_t n,
                                 int full_every, Coverage* cov, EngineConfig cfg) {
    Engine e(cfg);
    ReferenceEngine ref(cfg);
    for (const auto& s : symbols) e.add_symbol(s), ref.add_symbol(s);
    auto fail = [&](std::int64_t i, const std::string& what) {
        return "seed=" + std::to_string(seed) + " command=" + std::to_string(i) + ": " + what;
    };
    auto compare_sym = [&](SymbolId s, bool deep) -> std::string {
        if (s < 1 || s > 3) return {};  // commands aimed at an unknown symbol have nothing to compare
        const BookView a = e.book(s), b = ref.book(s);
        if (a.last_trade_px() != b.last_trade_px()) return "last trade differs in sym " + std::to_string(s);
        if (a.phase() != b.phase()) return "phase differs in sym " + std::to_string(s);
        if (!deep) return {};  // everything below is O(n) in the reference
        if (a.best_bid() != b.best_bid() || a.best_ask() != b.best_ask())
            return "best prices differ in sym " + std::to_string(s);
        Level la[10], lb[10];
        for (const Side sd : {Side::Buy, Side::Sell}) {
            const int na = a.depth(sd, la), nb = b.depth(sd, lb);
            if (na != nb) return "depth size differs";
            for (int j = 0; j < na; ++j)
                if (!(la[j] == lb[j])) return "depth level " + std::to_string(j) + " differs";
        }
        const InvariantReport rep = check_invariants(e, s);
        if (!rep.ok) return "invariant: " + rep.what;
        const auto& seen = f.seen();
        for (std::size_t j = 0; j < 4 && j < seen.size(); ++j) {
            const OrderId id = seen[seen.size() - 1 - j][0];
            if (a.queue_ahead(id) != b.queue_ahead(id)) return "queue_ahead differs for id " + std::to_string(id);
            if (e.order(id) != ref.order(id)) return "order() differs for id " + std::to_string(id);
        }
        return {};
    };
    for (std::int64_t i = 0; i < n; ++i) {
        const Command c = f.next(1000 + 10 * i);
        VectorSink a, b;
        const OrderId ia = e.submit(c, a), ib = ref.submit(c, b);
        if (ia != ib) return fail(i, "assigned ids differ");
        if (a.events.size() != b.events.size()) {
            return fail(i, "event counts differ " + std::to_string(a.events.size()) + " vs " + std::to_string(b.events.size()) +
                               (a.events.empty() ? "" : " first engine " + show(a.events[0])) +
                               (b.events.empty() ? "" : " first ref " + show(b.events[0])));
        }
        for (std::size_t j = 0; j < a.events.size(); ++j) {
            if (cov) {
                ++cov->kind[static_cast<std::size_t>(a.events[j].kind)], ++cov->events;
                if (a.events[j].kind == Event::Kind::Rejected) ++cov->reject[static_cast<std::size_t>(a.events[j].reject)];
                if (a.events[j].kind == Event::Kind::Cancelled) ++cov->cancel[static_cast<std::size_t>(a.events[j].cancel)];
            }
            if (!(a.events[j] == b.events[j]))
                return fail(i, "event " + std::to_string(j) + " engine " + show(a.events[j]) + " ref " + show(b.events[j]));
        }
        f.observe(c, ia);
        if (cov) ++cov->commands;
        const SymbolId s = c.kind == Command::Kind::New ? c.n.sym : c.kind == Command::Kind::Cancel ? c.c.sym
                           : c.kind == Command::Kind::Modify ? c.m.sym : c.p.sym;
        const bool deep = full_every <= 1 || i % full_every == 0;
        if (std::string w = compare_sym(s, deep); !w.empty()) return fail(i, w);
        if (i % (8 * std::max(1, full_every)) == 0) {
            for (SymbolId t = 1; t <= 3; ++t)
                if (std::string w = compare_sym(t, true); !w.empty()) return fail(i, w);
            if (e.state_hash() != ref.state_hash()) return fail(i, "state_hash differs");
            if (e.next_seq() != ref.next_seq()) return fail(i, "next_seq differs");
        }
    }
    if (e.state_hash() != ref.state_hash()) return fail(n, "final state_hash differs");
    return {};
}

inline std::string run_diff(std::uint64_t seed, std::int64_t n, int full_every, Coverage* cov = nullptr,
                            EngineConfig cfg = {1u << 14}) {
    return run_diff_with(Flow(seed), specs(), seed, n, full_every, cov, cfg);
}

}  // namespace meridian::exchange::flow
