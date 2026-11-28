// Random Command / Event generators over the whole value range of every field (codec tests).
#pragma once
#include <qc/rng.hpp>

#include <limits>

#include "meridian/exchange/types.hpp"

namespace cgen {
using namespace meridian;
using namespace meridian::exchange;

struct Gen {
    qc::RngStream& r;
    std::uint64_t u64() {
        const auto hi = static_cast<std::uint64_t>(r.next_u32());
        return (hi << 32) | r.next_u32();
    }
    std::int64_t i64() {
        switch (r.uniform_int(0, 5)) {
            case 0: return std::numeric_limits<std::int64_t>::min();
            case 1: return std::numeric_limits<std::int64_t>::max();
            case 2: return r.uniform_int(-5, 5);
            default: return static_cast<std::int64_t>(u64());
        }
    }
    std::uint32_t u32() { return r.next_u32(); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(r.next_u32()); }
    template <class E>
    E en(int max) { return static_cast<E>(r.uniform_int(0, max)); }
    bool b() { return (r.next_u32() & 1) != 0; }

    Command command() {
        Command c;
        c.kind = en<Command::Kind>(3);
        c.ts = i64();
        NewOrder& n = c.n;
        n.sym = u16(), n.owner = u32(), n.cl_id = u64(), n.side = en<Side>(1), n.type = en<OrdType>(4), n.tif = en<Tif>(5);
        n.px = i64(), n.stop_px = i64(), n.qty = i64(), n.display_qty = i64(), n.peg = en<PegRef>(3), n.peg_offset = i64();
        n.stp_group = u32(), n.stp = en<StpMode>(4), n.flags = u16();
        c.c = {u16(), u32(), u64()};
        c.m = {u16(), u32(), u64(), i64(), i64()};
        c.p = {u16(), en<Phase>(6)};
        return c;
    }
    Event event() {
        Event e;
        e.kind = en<Event::Kind>(10), e.seq = u64(), e.ts = i64(), e.sym = u16(), e.id = u64(), e.owner = u32();
        e.cl_id = u64(), e.side = en<Side>(1), e.px = i64(), e.qty = i64(), e.leaves = i64(), e.reject = en<Reject>(13);
        e.cancel = en<CancelReason>(6);
        Trade& t = e.trade;
        t.match_seq = u64(), t.sym = u16(), t.taker = u64(), t.maker = u64(), t.taker_owner = u32(), t.maker_owner = u32();
        t.px = i64(), t.qty = i64(), t.taker_side = en<Side>(1), t.maker_done = b(), t.taker_done = b(), t.auction = b();
        e.ind_px = i64(), e.paired = i64(), e.imbalance = i64(), e.imb_side = en<Side>(1), e.phase = en<Phase>(6);
        return e;
    }
};
}  // namespace cgen
