#include "meridian/exchange/invariants.hpp"

#include <string>

#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

InvariantReport check_invariants(const Engine& eng, SymbolId sym) {
    const Engine::Impl& im = *eng.impl_;
    const SymState* S = im.find(sym);
    auto fail = [](std::string w) { return InvariantReport{false, std::move(w)}; };
    if (!S) return fail("unknown symbol");
    std::uint32_t total = 0;
    std::size_t icebergs = 0, pegs = 0;
    std::string why;
    // One order of this symbol: indexed, positive, hidden / peg bookkeeping consistent.
    auto order = [&](std::uint32_t at, Where where) {
        const Order& o = im.pool[at];
        ++total;
        if (o.where != where) why = "order in the wrong structure";
        if (o.leaves <= 0) why = "non-positive leaves";
        if (o.sym != sym) why = "order of another symbol";
        if (im.map.find(o.id) != at) why = "order id not indexed to its slot";
        if (o.type == OrdType::Peg) {
            ++pegs;
            if (!S->pegs.count(o.id)) why = "peg missing from the peg set";
        }
        if ((o.flags & kIceberg) != 0) {
            const Ext& x = im.ext[at];
            if (x.display <= 0 || x.hidden < 0) why = "bad iceberg sizes";
            if (where == Where::Book) {
                ++icebergs;
                if (!S->ice.count(o.id)) why = "iceberg missing from the iceberg set";
                if (o.leaves > x.display) why = "iceberg shows more than its slice";
            }
        }
    };
    // An intrusive queue: links, FIFO sequence, sums.
    auto queue = [&](const LevelNode& L, Where where, bool fifo_seq) {
        Qty sum = 0;
        std::int32_t cnt = 0;
        std::uint32_t prev = kNil;
        Seq last_q = 0;
        for (std::uint32_t at = L.head; at != kNil; at = im.pool[at].next) {
            const Order& o = im.pool[at];
            if (o.prev != prev) why = "prev link broken";
            if (fifo_seq && cnt > 0 && o.queue_seq <= last_q) why = "FIFO queue_seq not increasing";
            order(at, where);
            last_q = o.queue_seq;
            sum += o.leaves;
            ++cnt;
            prev = at;
        }
        if (prev != L.tail) why = "tail link broken";
        if (sum != L.qty) why = "level qty != sum of leaves";
        if (cnt != L.count) why = "level count mismatch";
    };
    for (int sd = 0; sd < 2; ++sd) {
        const LadderSide& ls = S->sd[sd];
        std::uint64_t nonempty = 0;
        for (std::uint64_t k = 0; k < ls.lv.size(); ++k) {
            const LevelNode& L = ls.lv[k];
            const bool bit = ls.bm.test(k);
            if (bit != (L.head != kNil)) return fail("bitmap disagrees with level at slot " + std::to_string(k));
            if (L.head == kNil) {
                if (L.tail != kNil || L.qty != 0 || L.count != 0) return fail("empty level not zeroed");
                continue;
            }
            ++nonempty;
            queue(L, Where::Book, true);
            for (std::uint32_t at = L.head; at != kNil; at = im.pool[at].next)
                if (im.pool[at].px != S->px_of(k) || static_cast<int>(im.pool[at].side) != sd) return fail("order in wrong level");
        }
        if (nonempty != ls.bm.count_bits()) return fail("bitmap popcount mismatch");
        queue(S->mkt[sd], Where::MktQ, true);
        for (const auto& key : S->stops[sd]) {
            const std::uint32_t at = im.map.find(key.second);
            if (at == OrderMap::kAbsent) return fail("stop set holds a dead id");
            order(at, Where::Stop);
            if (static_cast<int>(im.pool[at].side) != sd || im.stop_key(at) != key) return fail("stop key mismatch");
        }
    }
    queue(S->pending, Where::Pending, false);
    for (const OrderId id : S->pegs) {
        const std::uint32_t at = im.map.find(id);
        if (at == OrderMap::kAbsent) return fail("peg set holds a dead id");
        if (im.pool[at].type != OrdType::Peg) return fail("non-peg in the peg set");
        if (im.pool[at].where == Where::Parked) order(at, Where::Parked);
    }
    if (!why.empty()) return fail(why);
    if (pegs != S->pegs.size()) return fail("peg count mismatch");
    if (icebergs != S->ice.size()) return fail("iceberg count mismatch");
    if (total != S->n_orders) return fail("symbol order count mismatch");
    if (S->ph == Phase::Continuous) {
        const Px b = S->best(Side::Buy), a = S->best(Side::Sell);
        if (b != kNoPx && a != kNoPx && b >= a) return fail("book is crossed");
        if (S->mkt[0].head != kNil || S->mkt[1].head != kNil) return fail("market order waiting in Continuous");
    }
    std::size_t all = 0;
    for (const auto& s : im.syms) all += s->n_orders;
    if (all != im.map.size() || all != im.pool.in_use()) return fail("global order count mismatch (map/pool)");
    return {};
}

}  // namespace meridian::exchange
