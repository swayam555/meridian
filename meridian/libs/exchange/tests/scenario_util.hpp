// Tiny scenario DSL for hand-written exchange tests. Commands are strings, expected events are strings.
//
//   "B 10@100 o1"            buy limit 10 @ 100, owner 1 (defaults: symbol 1, owner 1, tif Day)
//   "S 10@100 o2 ioc"        sell limit IOC.   Options (any order): gtc ioc fok post, g<n> stp group, cn co cb dec
//                            (STP mode), s<n> symbol, c<n> client id, @nopx handled as "B 10@nopx"
//   "BM 10 o1" / "SM 10 o1"  market buy / sell (options as above)
//   "X o1 #3"                cancel order id 3 as owner 1
//   "M o1 #3 10@101"         modify order id 3 to qty 10 (total remaining) at price 101
//   "PH 3"                   SetPhase (Closed 0, PreOpen 1, OpeningAuction 2, Continuous 3, PreClose 4,
//                            ClosingAuction 5, Halted 6)
//   "BS 3 ^105" / "SS .."    stop (market on trigger); "BL 5@106 ^105" / "SL .." stop-limit
//   "BP 3 pri+0" / "SP .."   peg: pri / mkt / mid followed by a signed offset
//   more options: d10 (iceberg display), atopen, atclose
//
// Event strings (see fmt):  A#1 B 10@100 o1 | R:BadQty | R:UnknownOrder#7 | T 3>1 5@100 m t | C#2 5 IocRemainder
//                           C#1 5 left3 Stp | P#4 6@100 | PH3 | ST#3 2@mkt | PR#2 @101 | PR#2 parked | IR#1 10@100
//                           I none | I 100 p6 i4B | U 100 p6 i0 | "T .. auc" for auction trades
// Rig runs the Engine and the ReferenceEngine in lockstep and checks they agree after every command.
#pragma once
#include <qc/test.hpp>

#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#include "meridian/exchange/engine.hpp"
#include "meridian/exchange/invariants.hpp"
#include "meridian/exchange/reference_engine.hpp"

namespace scn {
using namespace meridian;
using namespace meridian::exchange;

inline const char* reject_name(Reject r) {
    static const char* n[] = {"None", "UnknownSymbol", "BadQty", "BadPx", "PxOutOfRange", "UnknownOrder", "NotOwner",
                              "PostOnlyWouldCross", "FokNotFillable", "FokStpConflict", "WrongPhase", "Unsupported",
                              "PoolExhausted", "BadTifForType"};
    return n[static_cast<int>(r)];
}
inline const char* cancel_name(CancelReason r) {
    static const char* n[] = {"User", "IocRemainder", "MarketNoLiquidity", "Stp", "AuctionUnfilled", "SweepLimit", "Expired"};
    return n[static_cast<int>(r)];
}
inline std::string pxs(Px p) { return p == kNoPx ? "mkt" : std::to_string(p); }

inline std::string imb(const Event& e) {
    std::string s = "p" + std::to_string(e.paired) + " i" + std::to_string(e.imbalance);
    if (e.imbalance != 0) s += e.imb_side == Side::Buy ? "B" : "S";
    return s;
}

inline std::string fmt(const Event& e) {
    std::ostringstream o;
    switch (e.kind) {
        case Event::Kind::Accepted:
            o << "A#" << e.id << ' ' << (e.side == Side::Buy ? 'B' : 'S') << ' ' << e.qty << '@' << pxs(e.px) << " o" << e.owner;
            break;
        case Event::Kind::Rejected:
            o << "R:" << reject_name(e.reject);
            if (e.id != 0) o << '#' << e.id;
            break;
        case Event::Kind::Trade:
            o << "T " << e.trade.taker << '>' << e.trade.maker << ' ' << e.trade.qty << '@' << e.trade.px;
            if (e.trade.maker_done) o << " m";
            if (e.trade.taker_done) o << " t";
            if (e.trade.auction) o << " auc";
            break;
        case Event::Kind::Cancelled:
            o << "C#" << e.id << ' ' << e.qty;
            if (e.leaves != 0) o << " left" << e.leaves;
            o << ' ' << cancel_name(e.cancel);
            break;
        case Event::Kind::Replaced: o << "P#" << e.id << ' ' << e.qty << '@' << e.px; break;
        case Event::Kind::PhaseChanged: o << "PH" << static_cast<int>(e.phase); break;
        case Event::Kind::StopTriggered: o << "ST#" << e.id << ' ' << e.qty << '@' << pxs(e.px); break;
        case Event::Kind::PegRepriced:
            o << "PR#" << e.id;
            if (e.px == kNoPx) o << " parked";
            else o << " @" << e.px;
            break;
        case Event::Kind::IcebergRefill: o << "IR#" << e.id << ' ' << e.qty << '@' << e.px; break;
        case Event::Kind::Imbalance:
            if (e.ind_px == kNoPx) o << "I none";
            else o << "I " << e.ind_px << ' ' << imb(e);
            break;
        case Event::Kind::Uncross: o << "U " << e.ind_px << ' ' << imb(e); break;
    }
    return o.str();
}

inline SymbolSpec spec(SymbolId id, Px lo = 1, Px hi = 200) {
    SymbolSpec s;
    s.id = id;
    s.name = "S" + std::to_string(id);
    s.tick_px4 = 100;
    s.min_px = lo, s.max_px = hi, s.ref_px = (lo + hi) / 2;
    return s;
}

inline Command parse(const std::string& line, Ts ts) {
    std::istringstream is(line);
    std::string op, tok;
    is >> op;
    Command c;
    c.ts = ts;
    NewOrder& n = c.n;
    n.sym = 1, n.owner = 1;
    CancelOrder& x = c.c;
    ModifyOrder& m = c.m;
    x.sym = m.sym = 1, x.owner = m.owner = 1;
    Qty q = 0;
    Px px = kNoPx;
    OrderId id = 0;
    while (is >> tok) {
        if (tok == "gtc") n.tif = Tif::Gtc;
        else if (tok == "ioc") n.tif = Tif::Ioc;
        else if (tok == "fok") n.tif = Tif::Fok;
        else if (tok == "atopen") n.tif = Tif::AtOpen;
        else if (tok == "atclose") n.tif = Tif::AtClose;
        else if (tok == "post") n.flags |= kPostOnly;
        else if (tok.rfind("pri", 0) == 0) n.peg = PegRef::Primary, n.peg_offset = std::stoll(tok.substr(3));
        else if (tok.rfind("mkt", 0) == 0) n.peg = PegRef::Market, n.peg_offset = std::stoll(tok.substr(3));
        else if (tok.rfind("mid", 0) == 0) n.peg = PegRef::Mid, n.peg_offset = std::stoll(tok.substr(3));
        else if (tok[0] == '^') n.stop_px = std::stoll(tok.substr(1));
        else if (tok == "cn") n.stp = StpMode::CancelNewest;
        else if (tok == "co") n.stp = StpMode::CancelOldest;
        else if (tok == "cb") n.stp = StpMode::CancelBoth;
        else if (tok == "dec") n.stp = StpMode::Decrement;
        else if (tok[0] == 'd') n.display_qty = std::stoll(tok.substr(1));
        else if (tok[0] == 'g') n.stp_group = static_cast<std::uint32_t>(std::stoul(tok.substr(1)));
        else if (tok[0] == 's') n.sym = x.sym = m.sym = static_cast<SymbolId>(std::stoul(tok.substr(1)));
        else if (tok[0] == 'c') n.cl_id = std::stoull(tok.substr(1));
        else if (tok[0] == 'o') n.owner = x.owner = m.owner = static_cast<OwnerId>(std::stoul(tok.substr(1)));
        else if (tok[0] == '#') id = std::stoull(tok.substr(1));
        else if (tok.find('@') != std::string::npos) {
            q = std::stoll(tok.substr(0, tok.find('@')));
            const std::string p = tok.substr(tok.find('@') + 1);
            px = p == "nopx" ? kNoPx : std::stoll(p);
        } else q = std::stoll(tok);  // bare quantity (market orders)
    }
    if (op == "B" || op == "S" || op == "BM" || op == "SM" || op == "BS" || op == "SS" || op == "BL" || op == "SL" ||
        op == "BP" || op == "SP") {
        c.kind = Command::Kind::New;
        n.side = op[0] == 'B' ? Side::Buy : Side::Sell;
        const char t = op.size() == 2 ? op[1] : ' ';
        n.type = t == 'M' ? OrdType::Market : t == 'S' ? OrdType::Stop : t == 'L' ? OrdType::StopLimit
                 : t == 'P' ? OrdType::Peg : OrdType::Limit;
        n.qty = q;
        n.px = n.type == OrdType::Limit || n.type == OrdType::StopLimit ? px : kNoPx;
    } else if (op == "X") {
        c.kind = Command::Kind::Cancel;
        x.id = id;
    } else if (op == "M") {
        c.kind = Command::Kind::Modify;
        m.id = id, m.new_qty = q, m.new_px = px;
    } else if (op == "PH") {
        c.kind = Command::Kind::Phase;
        c.p.sym = n.sym;
        c.p.phase = static_cast<Phase>(q);
    }
    return c;
}

inline std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : " | ") + x;
    return s;
}

struct Rig {
    Engine eng;
    ReferenceEngine ref;
    Ts ts = 1000;
    std::vector<SymbolId> syms;
    OrderId max_id = 0;
    explicit Rig(std::initializer_list<SymbolSpec> specs = {spec(1)}, EngineConfig cfg = {1u << 12}) : eng(cfg), ref(cfg) {
        for (const auto& s : specs) {
            eng.add_symbol(s);
            ref.add_symbol(s);
            syms.push_back(s.id);
        }
    }
    // Runs one command on both engines. Returns the formatted events of the real engine (and checks the reference).
    std::vector<std::string> run(const std::string& line, OrderId* assigned = nullptr) {
        const Command c = parse(line, ts += 10);
        VectorSink a, b;
        const OrderId ia = eng.submit(c, a);
        const OrderId ib = ref.submit(c, b);
        CHECK_MESSAGE(a.events == b.events, "engine/reference events differ for: " << line);
        CHECK(ia == ib);
        CHECK(eng.state_hash() == ref.state_hash());
        for (const SymbolId s : syms) {
            const InvariantReport rep = check_invariants(eng, s);
            CHECK_MESSAGE(rep.ok, line << ": " << rep.what);
            CHECK(eng.book(s).phase() == ref.book(s).phase());
        }
        max_id = std::max(max_id, ia);
        for (OrderId id = 1; id <= max_id; ++id) {
            CHECK_MESSAGE(eng.order(id) == ref.order(id), line << ": order " << id);
            for (const SymbolId s : syms) CHECK(eng.book(s).queue_ahead(id) == ref.book(s).queue_ahead(id));
        }
        if (assigned) *assigned = ia;
        std::vector<std::string> out;
        for (const auto& e : a.events) out.push_back(fmt(e));
        return out;
    }
    // Run and compare to the expected event strings.
    void step(const std::string& line, std::initializer_list<const char*> want) {
        const auto got = run(line);
        std::vector<std::string> w(want.begin(), want.end());
        CHECK_MESSAGE(got == w, line << "\n  got:  " << join(got) << "\n  want: " << join(w));
    }
    // "10@100,5@99" bids best first; "-" for an empty side.
    std::string side_str(Side s, SymbolId sym = 1) const {
        Level lv[16];
        const int n = eng.book(sym).depth(s, lv);
        std::string o;
        for (int i = 0; i < n; ++i) o += (i ? "," : "") + std::to_string(lv[i].qty) + "@" + std::to_string(lv[i].px);
        return o.empty() ? "-" : o;
    }
    void book(const char* bids, const char* asks, SymbolId sym = 1) const {
        CHECK_MESSAGE(side_str(Side::Buy, sym) == bids, "bids: got " << side_str(Side::Buy, sym) << " want " << bids);
        CHECK_MESSAGE(side_str(Side::Sell, sym) == asks, "asks: got " << side_str(Side::Sell, sym) << " want " << asks);
        // the reference engine must show the same depth
        Level a[16], b[16];
        for (const Side s : {Side::Buy, Side::Sell}) {
            const int na = eng.book(sym).depth(s, a), nb = ref.book(sym).depth(s, b);
            CHECK(na == nb);
            for (int i = 0; i < na && i < nb; ++i) CHECK(a[i] == b[i]);
        }
    }
};

}  // namespace scn
