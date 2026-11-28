// Event loop, fundamental price path and event dispatch.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/flow/market_sim.hpp"

namespace meridian::flow {

exchange::SymbolSpec sim_symbol(SymbolId id, Px mid) {
    exchange::SymbolSpec s;
    s.id = id, s.name = "SIM", s.tick_px4 = 100;
    s.min_px = 1, s.max_px = 2 * mid - 1, s.ref_px = mid;
    return s;
}

MarketSim::MarketSim(SimConfig cfg, exchange::Engine& engine)
    : cfg_(std::move(cfg)), engine_(engine), fund_rng_(core::make_stream(cfg_.seed, 0, core::RngPurpose::Crowd)),
      fund_(static_cast<double>(cfg_.sym.ref_px)), vol_(std::max(0.0, cfg_.fundamental_vol_ticks_per_sqrt_s)) {
    if (cfg_.fundamental_dt < 1 || cfg_.horizon < 0) throw std::invalid_argument("MarketSim: bad config");
    engine_.add_symbol(cfg_.sym);
    fan_.sim = this;
    step_sd_ = vol_ * std::sqrt(static_cast<double>(cfg_.fundamental_dt) * 1e-9);
}

void MarketSim::add_agent(std::unique_ptr<Agent> a) {
    if (!a) throw std::invalid_argument("MarketSim: null agent");
    const std::uint32_t id = a->id();
    if (id == kInjectedSource || agents_.count(id)) throw std::invalid_argument("MarketSim: agent id taken");
    if (cfg_.fundamental_vol_ticks_per_sqrt_s < 0.0) {
        vol_ = std::max(vol_, a->fundamental_vol());
        step_sd_ = vol_ * std::sqrt(static_cast<double>(cfg_.fundamental_dt) * 1e-9);
    }
    auto it = agents_.emplace(id, Slot{std::move(a), core::make_stream(cfg_.seed, id, core::RngPurpose::Agent)}).first;
    schedule(id, it->second.agent->next_wakeup(now_, it->second.rng));
}

void MarketSim::add_sink(exchange::EventSink* s) {
    if (!s) throw std::invalid_argument("MarketSim: null sink");
    sinks_.push_back(s);
    if (auto* b = dynamic_cast<CommandBoundarySink*>(s)) boundary_.push_back(b);
}

void MarketSim::schedule(std::uint32_t source, Ts ts) {
    if (ts == kNever) return;
    queue_.push(Item{std::max(ts, now_ + 1), source, seq_++});
}

void MarketSim::inject(const exchange::Command& c) {
    const Ts ts = std::max(c.ts, now_);
    injected_.emplace(seq_, c);
    queue_.push(Item{ts, kInjectedSource, seq_++});
}

Px MarketSim::fundamental() const noexcept { return static_cast<Px>(std::llround(fund_)); }

void MarketSim::advance_to(Ts t) {
    now_ = t;
    const Ts steps = (t - fund_ts_) / cfg_.fundamental_dt;
    fund_ts_ += steps * cfg_.fundamental_dt;
    if (step_sd_ <= 0.0) return;
    const auto lo = static_cast<double>(cfg_.sym.min_px), hi = static_cast<double>(cfg_.sym.max_px);
    for (Ts k = 0; k < steps; ++k) fund_ = std::clamp(fund_ + step_sd_ * fund_rng_.normal(), lo, hi);
}

void MarketSim::dispatch(const exchange::Event& e) {
    ++events_;
    trace_.u32(static_cast<std::uint32_t>(e.kind));
    trace_.i64(e.ts);
    trace_.u64(e.id);
    trace_.u32(e.owner);
    trace_.u32(static_cast<std::uint32_t>(e.side));
    trace_.i64(e.px);
    trace_.i64(e.qty);
    trace_.i64(e.leaves);
    trace_.u32(static_cast<std::uint32_t>(e.reject));
    trace_.u64(e.trade.maker);
    for (exchange::EventSink* s : sinks_) s->on_event(e);
    if (const auto it = agents_.find(e.owner); it != agents_.end()) it->second.agent->on_event(e);
    if (e.kind == exchange::Event::Kind::Trade && e.trade.maker_owner != e.owner)
        if (const auto it = agents_.find(e.trade.maker_owner); it != agents_.end()) it->second.agent->on_event(e);
}

void MarketSim::submit(const exchange::Command& c) {
    ++commands_;
    engine_.submit(c, fan_);
    for (CommandBoundarySink* b : boundary_) b->on_command_end(now_);
}

bool MarketSim::step() {
    if (queue_.empty() || queue_.top().ts > cfg_.horizon) return false;
    const Item item = queue_.top();
    queue_.pop();
    advance_to(item.ts);
    if (item.source == kInjectedSource) {
        const auto it = injected_.find(item.seq);
        exchange::Command c = it->second;
        injected_.erase(it);
        c.ts = now_;
        submit(c);
        return true;
    }
    Slot& slot = agents_.at(item.source);
    const exchange::BookView book = engine_.book(cfg_.sym.id);
    AgentContext ctx;
    ctx.now = now_, ctx.book = &book, ctx.fundamental = fundamental(), ctx.rng = &slot.rng;
    ctx.fundamental_exact = fund_, ctx.sym = cfg_.sym.id;
    batch_.clear();
    slot.agent->act(ctx, batch_);
    for (exchange::Command& c : batch_) {
        c.ts = now_;
        c.n.owner = c.c.owner = c.m.owner = item.source;
        submit(c);
    }
    schedule(item.source, slot.agent->next_wakeup(now_, slot.rng));
    return true;
}

void MarketSim::run_until(Ts t) {
    t = std::min(t, cfg_.horizon);
    while (!queue_.empty() && queue_.top().ts <= t) step();
    if (t > now_) advance_to(t);
}

std::uint64_t MarketSim::state_hash() const {
    core::StateHasher h;
    h.u64(trace_.digest());
    h.u64(engine_.state_hash());
    h.u64(events_);
    h.u64(commands_);
    h.i64(now_);
    h.f64(fund_);
    return h.digest();
}

}  // namespace meridian::flow
