// Engine-side implementation of the BookView interface (per-symbol state).
#include "engine_impl.hpp"

namespace meridian::exchange::detail {

Px SymState::best(Side s) const {
    const Bitmap& bm = sd[static_cast<int>(s)].bm;
    const std::int64_t i = s == Side::Buy ? bm.highest() : bm.lowest();
    return i < 0 ? kNoPx : px_of(static_cast<std::uint64_t>(i));
}

Qty SymState::qty_at(Side s, Px p) const {
    if (p < spec.min_px || p > spec.max_px) return 0;
    return sd[static_cast<int>(s)].lv[slot(p)].qty;
}

int SymState::depth(Side s, std::span<Level> out) const {
    const LadderSide& ls = sd[static_cast<int>(s)];
    std::int64_t i = s == Side::Buy ? ls.bm.highest() : ls.bm.lowest();
    int n = 0;
    while (i >= 0 && n < static_cast<int>(out.size())) {
        const LevelNode& L = ls.lv[static_cast<std::size_t>(i)];
        out[static_cast<std::size_t>(n++)] = Level{px_of(static_cast<std::uint64_t>(i)), L.qty, L.count};
        if (s == Side::Buy) i = i == 0 ? -1 : ls.bm.prev_le(static_cast<std::uint64_t>(i) - 1);
        else i = static_cast<std::uint64_t>(i) + 1 >= ticks() ? -1 : ls.bm.next_ge(static_cast<std::uint64_t>(i) + 1);
    }
    return n;
}

std::int64_t SymState::queue_ahead(OrderId id) const {
    const std::uint32_t at = eng->map.find(id);
    if (at == OrderMap::kAbsent) return -1;
    const Order& o = eng->pool[at];
    if (o.sym != spec.id || o.where != Where::Book) return -1;
    std::int64_t ahead = 0;
    for (std::uint32_t i = sd[static_cast<int>(o.side)].lv[slot(o.px)].head; i != kNil && i != at; i = eng->pool[i].next)
        ahead += eng->pool[i].leaves;
    return ahead;
}

}  // namespace meridian::exchange::detail
