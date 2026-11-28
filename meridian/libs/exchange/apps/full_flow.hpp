// Seeded flow over every order type, TIF and phase (WP-07 differential, mer_book). Reuses random_flow's driver.
// Each symbol walks a random phase schedule, mostly Continuous; the generator tracks it to aim AtOpen / AtClose.
#pragma once
#include "random_flow.hpp"

namespace meridian::exchange::flow {

// As specs(), with a small stop cascade cap on symbol 2 so that carry-over happens.
inline std::vector<SymbolSpec> full_specs() {
    std::vector<SymbolSpec> v = specs();
    v[1].max_stop_cascade = 2;
    v[2].max_stop_cascade = 5;
    // A small size limit keeps one-lot-slice icebergs from producing most of the events as refill pairs, and makes
    // the oversize commands below invalid as intended.
    v[0].max_order_qty = v[1].max_order_qty = 1000;
    return v;
}

class FullFlow {
  public:
    explicit FullFlow(std::uint64_t seed) : r_(core::make_stream(seed, 11, core::RngPurpose::TestData)) {
        phase_.fill(Phase::Continuous);
    }

    Command next(Ts ts) {
        Command c;
        c.ts = ts;
        const SymbolId sym = static_cast<SymbolId>(u(1, 3));
        const OwnerId owner = static_cast<OwnerId>(u(1, 5));
        const Phase ph = phase_[sym];
        const int k = static_cast<int>(u(0, 999));
        const int phase_rate = ph == Phase::Continuous ? 8 : 60;  // leave other phases quickly
        if (k < phase_rate) return set_phase(c, sym, ph);
        if (k < 160) return cancel(c, sym, owner);
        if (k < 290) return modify(c, sym, owner);
        order(c, sym, owner, ph);
        if (k > 940) corrupt(c);  // ~6% of all commands, on top of the naturally rejected ones
        return c;
    }
    void observe(const Command& c, OrderId assigned) {
        if (assigned != 0) seen_.push_back({assigned, c.n.owner, c.n.sym});
        if (seen_.size() > 1000) seen_.erase(seen_.begin(), seen_.begin() + 700);
    }
    const std::vector<std::array<std::uint64_t, 3>>& seen() const { return seen_; }

  private:
    std::int64_t u(std::int64_t a, std::int64_t b) { return r_.uniform_int(a, b); }
    bool pct(int p) { return u(0, 99) < p; }
    static Qty lot(std::uint64_t s) { return s == 3 ? 5 : 1; }
    Px px() { return 100 + u(-8, 8); }

    Command& set_phase(Command& c, SymbolId sym, Phase ph) {
        c.kind = Command::Kind::Phase;
        Phase next = Phase::Continuous;
        const int k = static_cast<int>(u(0, 99));
        switch (ph) {
            case Phase::Continuous:
                next = k < 25 ? Phase::PreOpen : k < 45 ? Phase::OpeningAuction : k < 65 ? Phase::PreClose
                       : k < 80 ? Phase::ClosingAuction : k < 90 ? Phase::Halted : k < 95 ? Phase::Closed : Phase::Continuous;
                break;
            case Phase::PreOpen: next = k < 55 ? Phase::OpeningAuction : k < 85 ? Phase::Continuous : Phase::Halted; break;
            case Phase::OpeningAuction: next = k < 85 ? Phase::Continuous : Phase::Halted; break;
            case Phase::PreClose: next = k < 70 ? Phase::ClosingAuction : k < 85 ? Phase::Continuous : Phase::Closed; break;
            case Phase::ClosingAuction: next = k < 75 ? Phase::Closed : Phase::Continuous; break;
            case Phase::Closed: next = k < 50 ? Phase::PreOpen : k < 90 ? Phase::Continuous : Phase::OpeningAuction; break;
            case Phase::Halted: next = k < 60 ? Phase::Continuous : k < 80 ? Phase::OpeningAuction : Phase::Closed; break;
        }
        c.p.sym = sym, c.p.phase = next;
        phase_[sym] = next;
        return c;
    }

    void order(Command& c, SymbolId sym, OwnerId owner, Phase ph) {
        NewOrder& n = c.n;
        n.sym = sym, n.owner = owner, n.cl_id = ++cl_, n.side = pct(50) ? Side::Sell : Side::Buy;
        n.qty = lot(sym) * u(1, 12);
        n.stp_group = pct(60) ? 0 : static_cast<std::uint32_t>(u(1, 3));
        n.stp = static_cast<StpMode>(u(0, 4));
        const int t = static_cast<int>(u(0, 99));
        n.type = t < 55 ? OrdType::Limit : t < 65 ? OrdType::Market : t < 74 ? OrdType::Stop
                 : t < 83 ? OrdType::StopLimit : OrdType::Peg;
        n.tif = pct(80) ? Tif::Day : Tif::Gtc;
        if (n.type == OrdType::Limit || n.type == OrdType::Market) {
            const int f = static_cast<int>(u(0, 99));
            const bool opening = ph == Phase::PreOpen || ph == Phase::OpeningAuction;
            const bool closing = ph == Phase::PreClose || ph == Phase::ClosingAuction;
            if (f < 12) n.tif = Tif::Ioc;
            else if (f < 24) n.tif = Tif::Fok;
            else if (f < 45 && opening) n.tif = Tif::AtOpen;
            else if (f < 45 && closing) n.tif = Tif::AtClose;
            else if (f < 27) n.tif = pct(50) ? Tif::AtOpen : Tif::AtClose;  // mostly the wrong phase
        }
        if (n.type == OrdType::Limit || n.type == OrdType::StopLimit) n.px = px();
        if (n.type == OrdType::Stop || n.type == OrdType::StopLimit) n.stop_px = px();
        if (n.type == OrdType::Peg) {
            n.peg = static_cast<PegRef>(u(1, 3));
            n.peg_offset = u(-3, 3);
        }
        if ((n.type == OrdType::Limit || n.type == OrdType::StopLimit) && (n.tif == Tif::Day || n.tif == Tif::Gtc)) {
            if (pct(20)) n.display_qty = lot(sym) * u(1, 4);  // iceberg when below qty
            if (n.type == OrdType::Limit && pct(8)) n.flags = kPostOnly;
        }
    }

    void corrupt(Command& c) {
        NewOrder& n = c.n;
        switch (u(0, 11)) {
            case 0: n.qty = 0; break;
            case 1: n.qty = 1'000'000; break;
            case 2: n.px = kNoPx; break;
            case 3: n.px = pct(50) ? 0 : 5000; break;
            case 4: n.sym = 9; break;
            case 5: n.type = OrdType::StopLimit, n.stop_px = pct(50) ? kNoPx : 5000; break;
            case 6: n.type = OrdType::Peg, n.peg = PegRef::None; break;
            case 7: n.type = OrdType::Peg, n.peg = PegRef::Primary, n.peg_offset = Px{1} << 30; break;
            case 8: n.type = OrdType::Peg, n.qty = lot(n.sym) * 10, n.display_qty = lot(n.sym) * 2; break;
            case 9: n.display_qty = -1; break;
            case 10: n.sym = 3, n.qty = 10, n.display_qty = 3; break;
            default: n.flags = 4; break;
        }
    }

    bool pick(std::array<std::uint64_t, 3>& out) {
        if (seen_.empty()) return false;
        const std::int64_t back = u(0, std::min<std::int64_t>(static_cast<std::int64_t>(seen_.size()) - 1, 299));
        out = seen_[seen_.size() - 1 - static_cast<std::size_t>(back)];
        return true;
    }
    Command& cancel(Command& c, SymbolId sym, OwnerId owner) {
        std::array<std::uint64_t, 3> s{1'000'000, owner, sym};
        pick(s);
        c.kind = Command::Kind::Cancel;
        c.c = {static_cast<SymbolId>(pct(95) ? s[2] : sym), static_cast<OwnerId>(pct(92) ? s[1] : owner), s[0]};
        return c;
    }
    Command& modify(Command& c, SymbolId sym, OwnerId owner) {
        std::array<std::uint64_t, 3> s{1'000'000, owner, sym};
        pick(s);
        c.kind = Command::Kind::Modify;
        c.m = {static_cast<SymbolId>(pct(95) ? s[2] : sym), static_cast<OwnerId>(pct(92) ? s[1] : owner), s[0],
               pct(45) ? px() : 100, lot(s[2]) * u(0, 12)};
        if (pct(3)) c.m.new_qty = pct(50) ? lot(s[2]) * 100'000 : 1;
        return c;
    }

    qc::RngStream r_;
    std::uint64_t cl_ = 0;
    std::array<Phase, 4> phase_{};
    std::vector<std::array<std::uint64_t, 3>> seen_;  // {id, owner, sym}
};

inline std::string run_diff_full(std::uint64_t seed, std::int64_t n, int full_every, Coverage* cov = nullptr,
                                 EngineConfig cfg = {1u << 14}) {
    return run_diff_with(FullFlow(seed), full_specs(), seed, n, full_every, cov, cfg);
}

}  // namespace meridian::exchange::flow
