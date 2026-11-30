// I-8: one market per seed, three worlds: (a) a market maker alone, (b) a TWAP sell metaorder alone, (c) both. (a) and
// (b) are reproducible; in (c) the maker's inventory moves against the metaorder (is longer) on average, t > 3 over 20
// seeds. "Inventory" is the time average over the metaorder window, (c) minus (a): Avellaneda-Stoikov pulls inventory
// back within seconds, so the position at the single instant the window ends says nothing (it was tried first, gave
// t = 0.8, and is still printed as a soft check). The metaorder's shortfall with and without the maker is printed.
#include <unistd.h>

#include <memory>

#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "itest.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/mm/mm_strategy.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;
constexpr Ts kStart = 600 * kSec, kDur = 120 * kSec, kEnd = kStart + kDur + 10 * kSec;
constexpr OwnerId kMeta = 7000;
constexpr int kSlices = 40;

struct MetaTap final : flow::CommandBoundarySink {
    const exchange::Engine* eng = nullptr;
    core::StateHasher h;
    double arrival = 0.0, cost = 0.0, filled = 0.0;
    void on_event(const exchange::Event& e) override {
        h.u64(e.seq), h.u32(static_cast<std::uint32_t>(e.kind)), h.i64(e.px), h.i64(e.qty);
        if (e.kind == exchange::Event::Kind::Trade && e.trade.taker_owner == kMeta) {
            cost += (arrival - static_cast<double>(e.trade.px)) * static_cast<double>(e.trade.qty);  // sell shortfall
            filled += static_cast<double>(e.trade.qty);
        }
    }
    void on_command_end(Ts ts) override {
        const auto b = eng->book(1);
        if (ts <= kStart && b.best_bid() != kNoPx && b.best_ask() != kNoPx)
            arrival = 0.5 * static_cast<double>(b.best_bid() + b.best_ask());
    }
};

struct World {
    std::uint64_t hash = 0;
    double q_mean = 0.0, q_end_change = 0.0, shortfall = 0.0;
};

World run(std::uint64_t seed, bool maker, bool meta) {
    exchange::Engine eng({1u << 16});
    flow::SimConfig cfg;
    cfg.seed = seed, cfg.horizon = kEnd, cfg.sym = flow::sim_symbol(1);
    flow::MarketSim sim(cfg, eng);
    sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    MetaTap tap;
    tap.eng = &eng;
    sim.add_sink(&tap);
    for (int i = 0; meta && i < kSlices; ++i) {  // 40 market sells of 2 lots, evenly spaced
        auto c = flow::market_order(1, Side::Sell, 2);
        c.ts = kStart + kDur * i / kSlices;
        c.n.owner = kMeta;
        sim.inject(c);
    }
    mm::MmConfig mc;
    mc.model = mm::MmConfig::Model::AvellanedaStoikov, mc.gamma = 0.1, mc.k = 0.605, mc.A = 0.177, mc.max_inv = 10;
    mm::MmStrategy strat(mc, 1);
    const auto idle = bt::make_idle_strategy();
    bt::RunConfig rc;
    rc.seed = seed, rc.start = 300 * kSec, rc.end = kEnd;
    const auto lat = bt::lognormal_latency(200'000, 0.3, 300'000, 0.3, 100'000);
    const auto r = bt::run_sim(rc, sim, eng, 1, maker ? static_cast<bt::Strategy&>(strat) : *idle, *lat);
    World w;
    double q = 0.0, area = 0.0, q0 = 0.0;
    Ts last = kStart;
    for (const auto& f : r.fills) {  // in exchange-time order
        if (f.ts > kStart + kDur) break;
        const double d = static_cast<double>(f.side == Side::Buy ? f.qty : -f.qty);
        if (f.ts > kStart) area += q * static_cast<double>(f.ts - last), last = f.ts;
        q += d;
        if (f.ts <= kStart) q0 = q;
    }
    area += q * static_cast<double>(kStart + kDur - last);
    w.q_mean = area / static_cast<double>(kDur);
    w.q_end_change = q - q0;
    w.shortfall = tap.filled > 0 ? tap.cost / tap.filled : 0.0;
    tap.h.u64(r.hash);
    w.hash = tap.h.digest();
    return w;
}
}  // namespace

TEST_CASE("I-8: the market maker absorbs a sell metaorder") {
    constexpr int kSeeds = 20;
    std::vector<World> a(kSeeds), b(kSeeds), c(kSeeds);
    std::vector<int> same(kSeeds, 0);
    qc::parallel_blocks(kSeeds, 4, [&](std::int64_t i) {
        const auto s = static_cast<std::uint64_t>(i + 1);
        a[i] = run(s, true, false), b[i] = run(s, false, true), c[i] = run(s, true, true);
        same[i] = i >= 3 || (run(s, true, false).hash == a[i].hash && run(s, false, true).hash == b[i].hash);
    });
    qc::RunningStats dq, end, qc_only, is_b, is_c;
    core::StateHasher h;
    for (int i = 0; i < kSeeds; ++i) {
        CHECK(same[i] == 1);
        dq.add(c[i].q_mean - a[i].q_mean), qc_only.add(c[i].q_mean), end.add(c[i].q_end_change - a[i].q_end_change);
        is_b.add(b[i].shortfall), is_c.add(c[i].shortfall);
        h.u64(a[i].hash), h.u64(b[i].hash), h.u64(c[i].hash);
    }
    const double t = dq.mean() / dq.se();
    std::printf("I-8: maker mean inventory during the sell metaorder, (c) - (a): %+.3f +- %.3f lots (t %.1f); level in (c) "
                "%+.3f; end-of-window change (c) - (a) %+.2f +- %.2f (t %.1f); metaorder shortfall per lot without maker %.3f, "
                "with maker %.3f ticks\n", dq.mean(), dq.se(), t, qc_only.mean(), end.mean(), end.se(), end.mean() / end.se(),
                is_b.mean(), is_c.mean());
    meridian::testing::soft_true("soft_I8_end_inventory_change_t_gt_3", end.mean() / end.se() > 3.0);
    CHECK(dq.mean() > 0.0);
    CHECK(t > 3.0);  // TESTPLAN I-8 [H-stat]
    itest::write_digests("I-8", {{"worlds", h.digest()}});
}
