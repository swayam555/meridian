// Engine: stop trigger structures and the cascade (rule 7).
#include "engine_impl.hpp"

namespace meridian::exchange {
using namespace detail;

std::pair<Px, OrderId> Engine::Impl::stop_key(std::uint32_t idx) const {
    const Order& o = pool[idx];
    const Px p = ext[idx].stop_px;
    return {o.side == Side::Buy ? p : -p, o.id};  // ascending set order = firing order on both sides
}

// Moves every stop satisfied by the last trade price to the back of the pending queue: buys first, then sells.
void Engine::Impl::collect_stops(SymState& S) {
    if (!S.traded) return;
    S.traded = false;
    for (int sd = 0; sd < 2; ++sd) {
        auto& set = S.stops[sd];
        const Px lim = sd == 0 ? S.last_trade : -S.last_trade;
        while (!set.empty() && set.begin()->first <= lim) {
            const std::uint32_t at = map.find(set.begin()->second);
            set.erase(set.begin());
            pool[at].where = Where::Pending;
            push_back(S.pending, at);
        }
    }
}

// Processes triggered orders in FIFO order while the symbol is in Continuous and the per-command budget lasts.
void Engine::Impl::drain_stops(SymState& S, int& budget, EventSink& sink) {
    while (S.ph == Phase::Continuous && budget > 0 && S.pending.head != kNil) {
        --budget;
        const std::uint32_t at = S.pending.head;
        detach(S, at);
        Order& o = pool[at];
        o.type = o.type == OrdType::Stop ? OrdType::Market : OrdType::Limit;
        Taker t = taker_of(at);
        Event e;
        e.kind = Event::Kind::StopTriggered;
        e.sym = S.spec.id, e.id = o.id, e.owner = o.owner, e.cl_id = o.cl_id, e.side = o.side, e.px = o.px;
        e.qty = t.leaves, e.leaves = display_cap(at, t.leaves);
        emit(sink, e);
        run_slot(S, at, t, sink);
        collect_stops(S);
    }
}

}  // namespace meridian::exchange
