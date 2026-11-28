// Engine: public API, symbol registration, the per-command sequence and the state hash.
#include <algorithm>
#include <stdexcept>

#include "engine_impl.hpp"
#include "meridian/core/hash.hpp"
#include "meridian/core/hash.hpp"

namespace meridian::exchange {
using namespace detail;

Engine::Engine(const EngineConfig& c) : impl_(std::make_unique<Impl>(c)) {}
Engine::~Engine() = default;
Engine::Engine(Engine&&) noexcept = default;
Engine& Engine::operator=(Engine&&) noexcept = default;

void Engine::add_symbol(const SymbolSpec& s) { impl_->add_symbol(s); }
OrderId Engine::submit(const Command& c, EventSink& sink) { return impl_->submit(c, sink); }
Seq Engine::next_seq() const { return impl_->seq; }

BookView Engine::book(SymbolId s) const {
    const SymState* st = impl_->find(s);
    return st ? BookView(st) : BookView();
}

std::optional<OrderInfo> Engine::order(OrderId id) const {
    const std::uint32_t at = impl_->map.find(id);
    if (at == OrderMap::kAbsent) return std::nullopt;
    const Order& o = impl_->pool[at];
    OrderInfo info{o.id, o.owner, o.side, o.type, o.px, impl_->total(at), 0, 0, false};
    if (o.where == Where::Book || o.where == Where::MktQ) {
        info.display = o.leaves;
        info.hidden = info.leaves - o.leaves;
        info.resting = true;
    }
    return info;
}

Taker Engine::Impl::taker_of(std::uint32_t idx) const {
    const Order& o = pool[idx];
    Taker t;
    t.id = o.id, t.owner = o.owner, t.cl_id = o.cl_id, t.side = o.side, t.type = o.type, t.tif = o.tif, t.px = o.px;
    t.leaves = total(idx), t.flags = o.flags, t.stp_group = o.stp_group, t.stp = o.stp;
    return t;
}

Qty Engine::Impl::display_cap(std::uint32_t idx, Qty qty) const {
    return (pool[idx].flags & kIceberg) != 0 ? std::min(ext[idx].display, qty) : qty;
}

void Engine::Impl::add_symbol(const SymbolSpec& s) {
    // The unsigned difference is exact once min <= max (the signed one could overflow on hostile input).
    if (s.min_px > s.max_px || s.min_px == kNoPx || s.lot < 1 || s.max_order_qty < 1 || s.max_sweep_levels < 1 ||
        s.max_stop_cascade < 1 ||
        static_cast<std::uint64_t>(s.max_px) - static_cast<std::uint64_t>(s.min_px) >= (1ULL << 20))
        throw std::invalid_argument("exchange: bad SymbolSpec (range must satisfy 0 <= max-min < 2^20, lot >= 1)");
    if (find(s.id)) throw std::invalid_argument("exchange: duplicate symbol id");
    auto st = std::make_unique<SymState>();
    st->spec = s;
    st->eng = this;
    st->sd[0].init(st->ticks());
    st->sd[1].init(st->ticks());
    if (sym_idx.size() <= s.id) sym_idx.resize(static_cast<std::size_t>(s.id) + 1, -1);
    auto it = syms.begin();
    while (it != syms.end() && (*it)->spec.id < s.id) ++it;
    it = syms.insert(it, std::move(st));
    for (std::size_t i = static_cast<std::size_t>(it - syms.begin()); i < syms.size(); ++i)
        sym_idx[syms[i]->spec.id] = static_cast<std::int32_t>(i);
}

void Engine::Impl::reject(EventSink& sink, SymbolId sym, OrderId id, OwnerId owner, ClientOrderId cl, Side side, Px px,
                          Qty qty, Reject r, Phase ph) {
    Event e;
    e.kind = Event::Kind::Rejected;
    e.sym = sym;
    e.id = id;
    e.owner = owner;
    e.cl_id = cl;
    e.side = side;
    e.px = px;
    e.qty = qty;
    e.reject = r;
    e.phase = ph;
    emit(sink, e);
}

// One command: carried-over triggered stops, the command itself, new triggers and peg repricing until both settle,
// then the auction indication.
OrderId Engine::Impl::submit(const Command& c, EventSink& sink) {
    now = c.ts;
    const SymbolId sym = c.kind == Command::Kind::New      ? c.n.sym
                         : c.kind == Command::Kind::Cancel ? c.c.sym
                         : c.kind == Command::Kind::Modify ? c.m.sym
                                                           : c.p.sym;
    SymState* S = find(sym);
    if (!S) return dispatch(c, sink);  // rejected there
    S->traded = false;
    S->dirty = false;
    // Hot path: with no stop and no peg alive and no auction collecting, every step around the command is a no-op.
    const auto plain = [S] {
        return S->pending.head == kNil && S->stops[0].empty() && S->stops[1].empty() && S->pegs.empty() && !collecting(S->ph);
    };
    const bool quiet = plain();
    int budget = S->spec.max_stop_cascade;
    if (!quiet) {
        drain_stops(*S, budget, sink);
        S->traded = false;
        S->dirty = false;  // carried stops trade in Continuous; that is not an auction change
    }
    const OrderId id = dispatch(c, sink);
    if (!quiet || !plain()) finish_command(*S, budget, sink);
    return id;
}

// Everything that follows a command (rules 7, 9 and 10).
void Engine::Impl::finish_command(SymState& S, int budget, EventSink& sink) {
    if (S.ph == Phase::Continuous) collect_stops(S);
    do {
        drain_stops(S, budget, sink);
    } while (reprice_pegs(S, sink));
    if (S.dirty && collecting(S.ph)) auction_event(S, Event::Kind::Imbalance, indicative(S), sink);
}

OrderId Engine::Impl::dispatch(const Command& c, EventSink& sink) {
    switch (c.kind) {
        case Command::Kind::New: return new_order(c.n, sink);
        case Command::Kind::Cancel: cancel(c.c, sink); return 0;
        case Command::Kind::Modify: modify(c.m, sink); return 0;
        case Command::Kind::Phase: set_phase(c.p, sink); return 0;
    }
    return 0;
}

// Live orders field-wise: per symbol the book (sides, prices best-out, queue order), then, only where present,
// market orders, pending triggers, untriggered stops and parked pegs.
std::uint64_t Engine::state_hash() const {
    const Impl& im = *impl_;
    core::StateHasher h;
    auto order = [&](std::uint32_t at) {
        const Order& o = im.pool[at];
        h.u64(o.id);
        h.u32(o.owner);
        h.i64(o.px);
        h.i64(im.total(at));
        h.i64(o.leaves);  // visible
        h.u64(o.queue_seq);
    };
    auto queue = [&](const LevelNode& L) {
        for (std::uint32_t at = L.head; at != kNil; at = im.pool[at].next) order(at);
    };
    for (const auto& sp : im.syms) {
        const SymState& S = *sp;
        h.u32(S.spec.id);
        for (int sd = 0; sd < 2; ++sd) {
            const LadderSide& ls = S.sd[sd];
            h.u32(static_cast<std::uint32_t>(sd) | 0x80000000u);  // side marker, so an empty side still counts
            std::int64_t i = sd == 0 ? ls.bm.highest() : ls.bm.lowest();
            while (i >= 0) {
                queue(ls.lv[static_cast<std::size_t>(i)]);
                const std::uint64_t u = static_cast<std::uint64_t>(i);
                if (sd == 0) i = u == 0 ? -1 : ls.bm.prev_le(u - 1);
                else i = u + 1 >= S.ticks() ? -1 : ls.bm.next_ge(u + 1);
            }
        }
        for (int sd = 0; sd < 2; ++sd)
            if (S.mkt[sd].head != kNil) {
                h.u32(0x40000000u | static_cast<std::uint32_t>(sd));
                queue(S.mkt[sd]);
            }
        if (S.pending.head != kNil) {
            h.u32(0x20000000u);
            queue(S.pending);
        }
        std::vector<OrderId> ids;
        for (int sd = 0; sd < 2; ++sd)
            for (const auto& k : S.stops[sd]) ids.push_back(k.second);
        std::sort(ids.begin(), ids.end());
        if (!ids.empty()) h.u32(0x10000000u);
        for (const OrderId id : ids) {
            const std::uint32_t at = im.map.find(id);
            order(at);
            h.i64(im.ext[at].stop_px);
        }
        bool marked = false;
        for (const OrderId id : S.pegs) {
            const std::uint32_t at = im.map.find(id);
            if (im.pool[at].where != Where::Parked) continue;
            if (!marked) h.u32(0x08000000u), marked = true;
            order(at);
        }
    }
    return h.digest();
}

}  // namespace meridian::exchange
