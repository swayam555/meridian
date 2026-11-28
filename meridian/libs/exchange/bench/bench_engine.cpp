// mer_bench_engine [--quick] [--out FILE]: submit() throughput on a pre-generated command stream.
// Mix: 60% passive add, 30% cancel of a live order, 10% marketable (IOC limit through the touch, or market).
// Cases: 1 symbol, 8 symbols, and 1 symbol with 1e6 resting orders. Rows go to FILE (default bench_exchange.csv).
// The stream is generated on a shadow engine first, so the timed loop does nothing but submit().
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "meridian/core/bench.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"

using namespace meridian;
using namespace meridian::exchange;

namespace {
constexpr Px kMid = 50000;

struct CountSink final : EventSink {
    std::uint64_t events = 0, trades = 0;
    void on_event(const Event& e) override {
        ++events;
        trades += e.kind == Event::Kind::Trade;
    }
};

// Tracks live order ids from the shadow engine's events (lookup only; never iterated).
struct Live final : EventSink {
    struct Ref { OrderId id; SymbolId sym; OwnerId owner; };
    std::vector<Ref> v;
    std::unordered_map<OrderId, std::size_t> pos;
    void add(Ref r) { pos.emplace(r.id, v.size()), v.push_back(r); }
    void remove(OrderId id) {
        const auto it = pos.find(id);
        if (it == pos.end()) return;
        const std::size_t i = it->second;
        pos.erase(it);
        if (i + 1 != v.size()) v[i] = v.back(), pos[v[i].id] = i;
        v.pop_back();
    }
    void on_event(const Event& e) override {
        if (e.kind == Event::Kind::Trade && e.trade.maker_done) remove(e.trade.maker);
        if (e.kind == Event::Kind::Cancelled && e.leaves == 0) remove(e.id);
    }
};

struct Workload {
    int n_syms;
    std::int64_t deep;  // resting orders loaded before timing
    Px spread_ticks;    // passive orders are placed within this many ticks of the mid
};

std::vector<SymbolSpec> specs(int n) {
    std::vector<SymbolSpec> v;
    for (int i = 0; i < n; ++i) {
        SymbolSpec s;
        s.id = static_cast<SymbolId>(i + 1), s.name = "B", s.tick_px4 = 100;
        s.min_px = 1, s.max_px = 100000, s.ref_px = kMid;
        v.push_back(s);
    }
    return v;
}

Command add_order(qc::RngStream& r, SymbolId sym, Px spread) {
    Command c;
    NewOrder& n = c.n;
    n.sym = sym, n.owner = static_cast<OwnerId>(r.uniform_int(1, 64)), n.qty = r.uniform_int(1, 100);
    n.side = r.uniform_int(0, 1) ? Side::Sell : Side::Buy;
    const Px off = r.uniform_int(1, spread);
    n.px = n.side == Side::Buy ? kMid - off : kMid + off;
    return c;
}

void run_case(const char* name, const Workload& w, std::int64_t batches, const std::string& out) {
    constexpr std::int64_t kBatch = 1024;
    const std::int64_t warm = batches / 10 + 1, total = (batches + warm) * kBatch;
    const EngineConfig cfg{static_cast<std::uint32_t>(w.deep + 1'000'000)};

    auto rng = core::make_stream(2024, static_cast<std::uint64_t>(w.n_syms), core::RngPurpose::TestData);
    std::vector<Command> prefill, stream;
    prefill.reserve(static_cast<std::size_t>(w.deep) + 4096);
    stream.reserve(static_cast<std::size_t>(total));
    {
        Engine shadow(cfg);
        for (const auto& s : specs(w.n_syms)) shadow.add_symbol(s);
        Live live;
        auto apply = [&](const Command& c) {
            const OrderId id = shadow.submit(c, live);
            if (c.kind == Command::Kind::New && id != 0 && shadow.order(id)) live.add({id, c.n.sym, c.n.owner});
        };
        const std::int64_t base = w.deep > 0 ? w.deep : 1000 * w.n_syms;
        for (std::int64_t i = 0; i < base; ++i) {
            prefill.push_back(add_order(rng, static_cast<SymbolId>(1 + i % w.n_syms), w.spread_ticks));
            apply(prefill.back());
        }
        for (std::int64_t i = 0; i < total; ++i) {
            const auto k = rng.uniform_int(0, 99);
            const auto sym = static_cast<SymbolId>(rng.uniform_int(1, w.n_syms));
            Command c;
            if (k < 60 || live.v.empty()) c = add_order(rng, sym, w.spread_ticks);
            else if (k < 90) {
                const auto j = static_cast<std::size_t>(rng.uniform_int(0, static_cast<std::int64_t>(live.v.size()) - 1));
                c.kind = Command::Kind::Cancel;
                c.c = {live.v[j].sym, live.v[j].owner, live.v[j].id};
            } else {
                c = add_order(rng, sym, w.spread_ticks);
                const BookView b = shadow.book(sym);
                const Px touch = c.n.side == Side::Buy ? b.best_ask() : b.best_bid();
                if (touch == kNoPx || rng.uniform_int(0, 1)) c.n.type = OrdType::Market, c.n.px = kNoPx;
                else c.n.px = touch, c.n.tif = Tif::Ioc;
            }
            stream.push_back(c);
            apply(c);
        }
    }

    Engine eng(cfg);
    for (const auto& s : specs(w.n_syms)) eng.add_symbol(s);
    CountSink sink;
    for (const Command& c : prefill) eng.submit(c, sink);
    std::size_t at = 0;
    const core::BenchStats st = core::bench_batched(
        [&](std::int64_t b) {
            for (std::int64_t i = 0; i < b; ++i) eng.submit(stream[at++], sink);
        },
        kBatch, batches, warm);
    std::printf("%-20s p50=%8.1f ns  p90=%8.1f  p99=%8.1f  %7.2f Mops/s  (events %llu, trades %llu)\n", name,
                st.ns_per_op_p50, st.ns_per_op_p90, st.ns_per_op_p99, st.mops, (unsigned long long)sink.events,
                (unsigned long long)sink.trades);
    core::bench_write_csv(out, name, st);
}
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_exchange.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);
    const std::int64_t batches = quick ? 100 : 1500;
    run_case("engine_mix_1sym", {1, 0, 50}, batches, out);
    run_case("engine_mix_8sym", {8, 0, 50}, batches, out);
    run_case("engine_deep_1e6", {1, quick ? 100'000 : 1'000'000, 20000}, batches, out);
    return 0;
}
