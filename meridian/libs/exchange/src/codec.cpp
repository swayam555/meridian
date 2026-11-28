#include "meridian/exchange/codec.hpp"

#include <algorithm>

#include "bytes_io.hpp"

namespace meridian::exchange {
using detail::ByteReader;
using detail::ByteWriter;

namespace {
void put_new(ByteWriter& w, const NewOrder& n) {
    w.u16(n.sym), w.u32(n.owner), w.u64(n.cl_id), w.u8(static_cast<std::uint8_t>(n.side));
    w.u8(static_cast<std::uint8_t>(n.type)), w.u8(static_cast<std::uint8_t>(n.tif));
    w.i64(n.px), w.i64(n.stop_px), w.i64(n.qty), w.i64(n.display_qty), w.u8(static_cast<std::uint8_t>(n.peg));
    w.i64(n.peg_offset), w.u32(n.stp_group), w.u8(static_cast<std::uint8_t>(n.stp)), w.u16(n.flags);
}
NewOrder get_new(ByteReader& r) {
    NewOrder n;
    n.sym = r.u16(), n.owner = r.u32(), n.cl_id = r.u64(), n.side = static_cast<Side>(r.bounded(1));
    n.type = static_cast<OrdType>(r.bounded(4)), n.tif = static_cast<Tif>(r.bounded(5));
    n.px = r.i64(), n.stop_px = r.i64(), n.qty = r.i64(), n.display_qty = r.i64(), n.peg = static_cast<PegRef>(r.bounded(3));
    n.peg_offset = r.i64(), n.stp_group = r.u32(), n.stp = static_cast<StpMode>(r.bounded(4)), n.flags = r.u16();
    return n;
}
bool flag(ByteReader& r) { return r.bounded(1) != 0; }

void put_trade(ByteWriter& w, const Trade& t) {
    w.u64(t.match_seq), w.u16(t.sym), w.u64(t.taker), w.u64(t.maker), w.u32(t.taker_owner), w.u32(t.maker_owner);
    w.i64(t.px), w.i64(t.qty), w.u8(static_cast<std::uint8_t>(t.taker_side));
    w.u8(t.maker_done), w.u8(t.taker_done), w.u8(t.auction);
}
Trade get_trade(ByteReader& r) {
    Trade t;
    t.match_seq = r.u64(), t.sym = r.u16(), t.taker = r.u64(), t.maker = r.u64(), t.taker_owner = r.u32();
    t.maker_owner = r.u32(), t.px = r.i64(), t.qty = r.i64(), t.taker_side = static_cast<Side>(r.bounded(1));
    t.maker_done = flag(r), t.taker_done = flag(r), t.auction = flag(r);
    return t;
}
}  // namespace

std::size_t encode_command(const Command& c, std::span<std::byte> out) {
    if (out.size() < kCommandBytes) return 0;
    std::vector<std::byte> v;
    v.reserve(kCommandBytes);
    ByteWriter w(v);
    w.u8(static_cast<std::uint8_t>(c.kind)), w.i64(c.ts);
    put_new(w, c.n);
    w.u16(c.c.sym), w.u32(c.c.owner), w.u64(c.c.id);
    w.u16(c.m.sym), w.u32(c.m.owner), w.u64(c.m.id), w.i64(c.m.new_px), w.i64(c.m.new_qty);
    w.u16(c.p.sym), w.u8(static_cast<std::uint8_t>(c.p.phase));
    std::copy(v.begin(), v.end(), out.begin());
    return v.size();
}

std::optional<Command> decode_command(std::span<const std::byte> in) {
    if (in.size() < kCommandBytes) return std::nullopt;
    ByteReader r(in);
    Command c;
    c.kind = static_cast<Command::Kind>(r.bounded(3));
    c.ts = r.i64();
    c.n = get_new(r);
    c.c.sym = r.u16(), c.c.owner = r.u32(), c.c.id = r.u64();
    c.m.sym = r.u16(), c.m.owner = r.u32(), c.m.id = r.u64(), c.m.new_px = r.i64(), c.m.new_qty = r.i64();
    c.p.sym = r.u16(), c.p.phase = static_cast<Phase>(r.bounded(6));
    if (!r.ok()) return std::nullopt;
    return c;
}

std::size_t encode_event(const Event& e, std::span<std::byte> out) {
    if (out.size() < kEventBytes) return 0;
    std::vector<std::byte> v;
    v.reserve(kEventBytes);
    ByteWriter w(v);
    w.u8(static_cast<std::uint8_t>(e.kind)), w.u64(e.seq), w.i64(e.ts), w.u16(e.sym), w.u64(e.id), w.u32(e.owner);
    w.u64(e.cl_id), w.u8(static_cast<std::uint8_t>(e.side)), w.i64(e.px), w.i64(e.qty), w.i64(e.leaves);
    w.u8(static_cast<std::uint8_t>(e.reject)), w.u8(static_cast<std::uint8_t>(e.cancel));
    put_trade(w, e.trade);
    w.i64(e.ind_px), w.i64(e.paired), w.i64(e.imbalance), w.u8(static_cast<std::uint8_t>(e.imb_side));
    w.u8(static_cast<std::uint8_t>(e.phase));
    std::copy(v.begin(), v.end(), out.begin());
    return v.size();
}

std::optional<Event> decode_event(std::span<const std::byte> in) {
    if (in.size() < kEventBytes) return std::nullopt;
    ByteReader r(in);
    Event e;
    e.kind = static_cast<Event::Kind>(r.bounded(10));
    e.seq = r.u64(), e.ts = r.i64(), e.sym = r.u16(), e.id = r.u64(), e.owner = r.u32(), e.cl_id = r.u64();
    e.side = static_cast<Side>(r.bounded(1)), e.px = r.i64(), e.qty = r.i64(), e.leaves = r.i64();
    e.reject = static_cast<Reject>(r.bounded(13)), e.cancel = static_cast<CancelReason>(r.bounded(6));
    e.trade = get_trade(r);
    e.ind_px = r.i64(), e.paired = r.i64(), e.imbalance = r.i64(), e.imb_side = static_cast<Side>(r.bounded(1));
    e.phase = static_cast<Phase>(r.bounded(6));
    if (!r.ok()) return std::nullopt;
    return e;
}

static_assert(kCommandBytes == 1 + 8 + 65 + 14 + 30 + 3 && kEventBytes == 66 + 54 + 26);

}  // namespace meridian::exchange
