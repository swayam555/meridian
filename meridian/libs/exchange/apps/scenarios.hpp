// Scripted demonstrations for `mer_book --scenario auction|stops|iceberg`: each command and its events, with books.
#pragma once
#include <cstdio>
#include <string>

#include "meridian/exchange/engine.hpp"
#include "meridian/exchange/invariants.hpp"

namespace meridian::exchange::demo {

inline const char* phase_name(Phase p) {
    static const char* n[] = {"Closed", "PreOpen", "OpeningAuction", "Continuous", "PreClose", "ClosingAuction", "Halted"};
    return n[static_cast<int>(p)];
}
inline const char* side_name(Side s) { return s == Side::Buy ? "buy" : "sell"; }
inline std::string px_text(Px p) { return p == kNoPx ? "mkt" : std::to_string(p); }

class Printer final : public EventSink {
  public:
    void on_event(const Event& e) override {
        const auto id = static_cast<unsigned long long>(e.id);
        const auto qty = static_cast<long long>(e.qty), leaves = static_cast<long long>(e.leaves);
        const std::string px = px_text(e.px);
        switch (e.kind) {
            case Event::Kind::Accepted:
                std::printf("    accepted      #%llu %s %lld @ %s\n", id, side_name(e.side), qty, px.c_str());
                break;
            case Event::Kind::Rejected: std::printf("    rejected      reason %d\n", static_cast<int>(e.reject)); break;
            case Event::Kind::Trade:
                std::printf("    trade         %lld @ %lld  (#%llu x #%llu)%s\n", qty, static_cast<long long>(e.px),
                            static_cast<unsigned long long>(e.trade.taker), static_cast<unsigned long long>(e.trade.maker),
                            e.trade.auction ? "  auction" : "");
                break;
            case Event::Kind::Cancelled: {
                static const char* why[] = {"user", "IOC remainder", "no liquidity", "STP", "auction unfilled", "sweep limit", "expired"};
                std::printf("    cancelled     #%llu %lld (%s)\n", id, qty, why[static_cast<int>(e.cancel)]);
                break;
            }
            case Event::Kind::Replaced: std::printf("    replaced      #%llu %lld @ %s\n", id, qty, px.c_str()); break;
            case Event::Kind::StopTriggered: std::printf("    STOP FIRED    #%llu %lld @ %s\n", id, qty, px.c_str()); break;
            case Event::Kind::PegRepriced:
                std::printf("    peg repriced  #%llu -> %s\n", id, e.px == kNoPx ? "parked" : px.c_str());
                break;
            case Event::Kind::IcebergRefill:
                std::printf("    refill        #%llu shows %lld @ %s (%lld left)\n", id, qty, px.c_str(), leaves);
                break;
            case Event::Kind::Imbalance:
            case Event::Kind::Uncross:
                std::printf("    %-13s price %s  paired %lld  imbalance %lld %s\n",
                            e.kind == Event::Kind::Imbalance ? "imbalance" : "UNCROSS",
                            e.ind_px == kNoPx ? "none" : std::to_string(e.ind_px).c_str(), static_cast<long long>(e.paired),
                            static_cast<long long>(e.imbalance), e.imbalance == 0 ? "" : side_name(e.imb_side));
                break;
            case Event::Kind::PhaseChanged: std::printf("    phase         %s\n", phase_name(e.phase)); break;
        }
    }
};

class Script {
  public:
    Script() {
        SymbolSpec s;
        s.id = 1, s.name = "DEMO", s.tick_px4 = 100, s.min_px = 1, s.max_px = 200, s.ref_px = 100;
        eng_.add_symbol(s);
    }
    void order(const char* what, Side side, Qty qty, Px px, OrdType type = OrdType::Limit, Px stop = kNoPx, Qty display = 0) {
        Command c;
        c.n.sym = 1, c.n.owner = ++owner_, c.n.side = side, c.n.qty = qty, c.n.px = px, c.n.type = type;
        c.n.stop_px = stop, c.n.display_qty = display;
        submit(what, c);
    }
    void phase(Phase p) {
        Command c;
        c.kind = Command::Kind::Phase;
        c.p = {1, p};
        submit((std::string("set phase ") + phase_name(p)).c_str(), c);
    }
    void book() const {
        Level b[8], a[8];
        const BookView v = eng_.book(1);
        const int nb = v.depth(Side::Buy, b), na = v.depth(Side::Sell, a);
        std::printf("  book: bids");
        for (int i = 0; i < nb; ++i) std::printf(" %lld@%lld", static_cast<long long>(b[i].qty), static_cast<long long>(b[i].px));
        std::printf(nb ? "  | asks" : " -  | asks");
        for (int i = 0; i < na; ++i) std::printf(" %lld@%lld", static_cast<long long>(a[i].qty), static_cast<long long>(a[i].px));
        std::printf(na ? "\n" : " -\n");
    }
    // 0 when the invariants held after every command.
    int status() const { return ok_ ? 0 : 1; }

  private:
    void submit(const char* what, Command& c) {
        c.ts = ++ts_;
        std::printf("> %s\n", what);
        Printer p;
        eng_.submit(c, p);
        const InvariantReport rep = check_invariants(eng_, 1);
        if (!rep.ok) std::fprintf(stderr, "INVARIANT FAILED: %s\n", rep.what.c_str()), ok_ = false;
    }
    Engine eng_{{1024}};
    OwnerId owner_ = 0;
    Ts ts_ = 0;
    bool ok_ = true;
};

inline int run_scenario(const std::string& name) {
    Script s;
    if (name == "auction") {
        std::printf("Opening auction: orders accumulate without matching, then uncross at a single price.\n");
        s.phase(Phase::OpeningAuction);
        s.order("buy 100 @ 102", Side::Buy, 100, 102);
        s.order("sell 60 @ 99", Side::Sell, 60, 99);
        s.order("buy 30 at market", Side::Buy, 30, kNoPx, OrdType::Market);
        s.order("sell 90 @ 101", Side::Sell, 90, 101);
        s.order("buy 40 @ 100", Side::Buy, 40, 100);
        s.order("sell 50 @ 103", Side::Sell, 50, 103);
        s.book();
        s.phase(Phase::Continuous);
        s.book();
    } else if (name == "stops") {
        std::printf("Stop cascade: each triggered sell stop trades down into the next one.\n");
        for (Px p = 100; p >= 97; --p) s.order(("bid 5 @ " + std::to_string(p)).c_str(), Side::Buy, 5, p);
        for (Px p = 100; p >= 98; --p)
            s.order(("sell stop 5, trigger " + std::to_string(p)).c_str(), Side::Sell, 5, kNoPx, OrdType::Stop, p);
        s.book();
        s.order("sell 5 @ 100 (prints at 100)", Side::Sell, 5, 100);
        s.book();
    } else if (name == "iceberg") {
        std::printf("Iceberg: 100 lots shown 10 at a time; each refill joins the back of the queue.\n");
        s.order("sell 100 @ 101, display 10", Side::Sell, 100, 101, OrdType::Limit, kNoPx, 10);
        s.order("sell 5 @ 101", Side::Sell, 5, 101);
        s.book();
        s.order("buy 25 @ 101", Side::Buy, 25, 101);
        s.book();
    } else {
        std::fprintf(stderr, "mer_book: unknown scenario '%s' (auction, stops, iceberg)\n", name.c_str());
        return 2;
    }
    return s.status();
}

}  // namespace meridian::exchange::demo
