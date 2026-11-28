// Engine: save / load. Layout "EXC2": counters, then per symbol the spec, phase, last trade, peg reference and every
// live order in a canonical order (book, market queues, pending triggers, stops, parked pegs).
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "bytes_io.hpp"
#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

namespace {
constexpr std::uint32_t kSaveMagic = 0x32435845;  // "EXC2"
}

void Engine::save(std::vector<std::byte>& out) const {
    const Impl& im = *impl_;
    ByteWriter w(out);
    w.u32(kSaveMagic);
    w.u64(im.next_id), w.u64(im.seq), w.u64(im.match_seq), w.u64(im.qseq);
    w.u32(im.syms.size());
    std::vector<std::uint32_t> live;
    for (const auto& sp : im.syms) {
        const SymState& S = *sp;
        const SymbolSpec& s = S.spec;
        w.u16(s.id);
        w.u32(s.name.size());
        for (const char ch : s.name) w.u8(static_cast<unsigned char>(ch));
        w.i64(s.tick_px4), w.i64(s.min_px), w.i64(s.max_px), w.i64(s.ref_px), w.i64(s.lot), w.i64(s.max_order_qty);
        w.i32(s.max_sweep_levels), w.i32(s.max_stop_cascade);
        w.u8(static_cast<std::uint8_t>(S.ph));
        w.i64(S.last_trade), w.i64(S.peg_bid), w.i64(S.peg_ask);

        live.clear();
        auto queue = [&](const LevelNode& L) {
            for (std::uint32_t at = L.head; at != kNil; at = im.pool[at].next) live.push_back(at);
        };
        for (int sd = 0; sd < 2; ++sd) {
            const LadderSide& ls = S.sd[sd];
            for (std::int64_t i = ls.bm.lowest(); i >= 0;) {
                queue(ls.lv[static_cast<std::size_t>(i)]);
                const std::uint64_t k = static_cast<std::uint64_t>(i) + 1;
                i = k >= S.ticks() ? -1 : ls.bm.next_ge(k);
            }
        }
        queue(S.mkt[0]), queue(S.mkt[1]), queue(S.pending);
        for (int sd = 0; sd < 2; ++sd)
            for (const auto& key : S.stops[sd]) live.push_back(im.map.find(key.second));
        for (const OrderId id : S.pegs)
            if (const std::uint32_t at = im.map.find(id); im.pool[at].where == Where::Parked) live.push_back(at);

        w.u32(live.size());
        for (const std::uint32_t at : live) {
            const Order& o = im.pool[at];
            const bool ice = (o.flags & kIceberg) != 0;
            const bool stop = o.where == Where::Stop || o.where == Where::Pending;
            const Ext x = ice || stop || o.type == OrdType::Peg ? im.ext[at] : Ext{};
            w.u64(o.id), w.u32(o.owner), w.u64(o.cl_id), w.u32(o.stp_group), w.i64(o.px), w.i64(o.leaves);
            w.u64(o.queue_seq), w.u8(o.flags & kPostOnly), w.u8(static_cast<std::uint8_t>(o.side));
            w.u8(static_cast<std::uint8_t>(o.tif)), w.u8(static_cast<std::uint8_t>(o.stp));
            w.u8(static_cast<std::uint8_t>(o.type)), w.u8(static_cast<std::uint8_t>(o.where));
            w.i64(ice ? x.hidden : 0), w.i64(ice ? x.display : 0), w.i64(stop ? x.stop_px : kNoPx);
            const bool peg = o.type == OrdType::Peg;
            w.i64(peg ? x.offset : 0), w.u8(static_cast<std::uint8_t>(peg ? x.peg : PegRef::None));
        }
    }
}

void Engine::load(std::span<const std::byte> in) {
    auto fresh = std::make_unique<Impl>(impl_->cfg);
    Impl& im = *fresh;
    ByteReader r(in);
    auto bad = [](const char* what) { throw std::invalid_argument(std::string("exchange: load: ") + what); };
    if (r.u32() != kSaveMagic) bad("bad magic");
    im.next_id = r.u64(), im.seq = r.u64(), im.match_seq = r.u64(), im.qseq = r.u64();
    const std::uint32_t nsym = r.u32();
    for (std::uint32_t k = 0; k < nsym && r.ok(); ++k) {
        SymbolSpec s;
        s.id = r.u16();
        const std::uint32_t nl = r.u32();
        if (nl > r.remaining()) bad("truncated");
        for (std::uint32_t j = 0; j < nl; ++j) s.name.push_back(static_cast<char>(r.u8()));
        s.tick_px4 = r.i64(), s.min_px = r.i64(), s.max_px = r.i64(), s.ref_px = r.i64(), s.lot = r.i64();
        s.max_order_qty = r.i64();
        s.max_sweep_levels = r.i32(), s.max_stop_cascade = r.i32();
        const Phase ph = static_cast<Phase>(r.bounded(6));
        const Px lt = r.i64(), pbid = r.i64(), pask = r.i64();
        const std::uint32_t no = r.u32();
        if (!r.ok()) break;
        im.add_symbol(s);  // validates the spec (throws invalid_argument)
        SymState& S = *im.find(s.id);
        S.ph = ph;
        S.last_trade = lt, S.peg_bid = pbid, S.peg_ask = pask;
        auto in_range = [&](Px p) { return p != kNoPx && p >= s.min_px && p <= s.max_px; };
        if (no > im.pool.capacity() - im.pool.in_use()) bad("order count exceeds pool");
        for (std::uint32_t j = 0; j < no && r.ok(); ++j) {
            Order o;
            Ext x;
            o.id = r.u64(), o.owner = r.u32(), o.cl_id = r.u64(), o.stp_group = r.u32(), o.px = r.i64();
            o.leaves = r.i64(), o.queue_seq = r.u64(), o.flags = r.bounded(kPostOnly);
            o.side = static_cast<Side>(r.bounded(1)), o.tif = static_cast<Tif>(r.bounded(5));
            o.stp = static_cast<StpMode>(r.bounded(4)), o.type = static_cast<OrdType>(r.bounded(4));
            const Where where = static_cast<Where>(r.bounded(5));
            x.hidden = r.i64(), x.display = r.i64(), x.stop_px = r.i64(), x.offset = r.i64();
            x.peg = static_cast<PegRef>(r.bounded(3));
            if (!r.ok()) break;
            if (o.id == 0 || o.id >= im.next_id || o.queue_seq >= im.qseq || im.map.find(o.id) != OrderMap::kAbsent ||
                o.leaves <= 0 || o.leaves > s.max_order_qty || x.display < 0 || x.hidden < 0 ||
                x.hidden > s.max_order_qty - o.leaves || (x.display == 0 && x.hidden != 0) ||
                (x.display > 0 && o.leaves > x.display && where == Where::Book) ||
                // only a book order has a reserve (refills put it on its price level), and only limits are icebergs
                (where != Where::Book && x.hidden != 0) ||
                (x.display > 0 && o.type != OrdType::Limit && o.type != OrdType::StopLimit))
                bad("bad order record");
            const bool peg = o.type == OrdType::Peg;
            const bool stop = o.type == OrdType::Stop || o.type == OrdType::StopLimit;
            if (peg && (x.peg == PegRef::None || x.offset >= kMaxPegOffset || x.offset <= -kMaxPegOffset || x.display != 0))
                bad("bad peg");
            bool ok = false;
            switch (where) {
                case Where::Book: ok = (o.type == OrdType::Limit || peg) && in_range(o.px); break;
                case Where::MktQ: ok = o.type == OrdType::Market && o.px == kNoPx && ph != Phase::Continuous; break;
                case Where::Stop:
                case Where::Pending:
                    ok = stop && in_range(x.stop_px) && x.hidden == 0 &&
                         (o.type == OrdType::Stop ? o.px == kNoPx : in_range(o.px));
                    break;
                case Where::Parked: ok = peg && o.px == kNoPx; break;
                case Where::Detached: break;
            }
            if (!ok) bad("order does not fit its queue");
            o.sym = s.id;
            o.where = where;
            if (x.display > 0) o.flags |= kIceberg;
            const std::uint32_t at = im.pool.acquire();
            im.pool[at] = o;
            if (x.display > 0 || stop || peg) im.ext_slot(at) = x;
            im.map.insert(o.id, at);
            ++S.n_orders;
            if (peg) S.pegs.insert(o.id);
            auto append = [&](LevelNode& L) {
                if (L.qty > std::numeric_limits<Qty>::max() - o.leaves) bad("level quantity overflow");
                im.push_back(L, at);
            };
            if (where == Where::Book || where == Where::MktQ) {
                LevelNode& L = where == Where::Book ? S.sd[static_cast<int>(o.side)].lv[S.slot(o.px)]
                                                    : S.mkt[static_cast<int>(o.side)];
                if (L.tail != kNil && im.pool[L.tail].queue_seq >= o.queue_seq) bad("queue order");
                append(L);
                if (where == Where::Book) {
                    S.sd[static_cast<int>(o.side)].bm.set(S.slot(o.px));
                    if (x.display > 0) S.ice.insert(o.id);
                }
            } else if (where == Where::Pending) {
                append(S.pending);
            } else if (where == Where::Stop) {
                S.stops[static_cast<int>(o.side)].insert(im.stop_key(at));
            }
        }
        const Px bid = S.best(Side::Buy), ask = S.best(Side::Sell);
        if (r.ok() && S.ph == Phase::Continuous && bid != kNoPx && ask != kNoPx && bid >= ask) bad("crossed book");
    }
    if (!r.ok() || r.remaining() != 0) bad("truncated or trailing bytes");
    for (const auto& s : im.syms) s->dirty = false;
    impl_ = std::move(fresh);
}

}  // namespace meridian::exchange
