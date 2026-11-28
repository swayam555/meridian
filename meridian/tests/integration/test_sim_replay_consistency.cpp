// I-4: the same latent-crowd market and the same strategy (one lot, two ticks behind the touch) in SimVenue and in
// ReplayVenue on the ITCH recording of the strategy-free market. A recording can only agree with the simulator while
// the other agents behave as if our order were not there, so each run is classified first: "clean" if the other
// agents' events are identical with and without the order up to the first fill in either venue, "impacted" otherwise
// (once our order becomes the best price, the latent crowd's reveal rule moves with it). Clean runs must agree exactly
// on fill time, price and side; impacted runs are counted and printed. The PnL difference is printed, not asserted.
#include <unistd.h>

#include <memory>
#include <set>
#include <tuple>

#include <qc/parallel.hpp>

#include "itest.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/replay_venue.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;
constexpr Ts kHorizon = 600 * kSec;
constexpr int kSeeds = 8;

struct Market {
    exchange::Engine eng{{1u << 16}};
    flow::SimConfig cfg;
    std::unique_ptr<flow::MarketSim> sim;
    explicit Market(std::uint64_t seed) {
        cfg.seed = seed, cfg.horizon = kHorizon, cfg.sym = flow::sim_symbol(1);
        sim = std::make_unique<flow::MarketSim>(cfg, eng);
        sim->add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
        sim->add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    }
};

void record(const std::string& path, std::uint64_t seed) {
    struct Tap final : flow::CommandBoundarySink {
        feed::ItchFileWriter w;
        feed::ItchPublisher pub;
        Tap(const std::string& p, const exchange::SymbolSpec& s)
            : w(p), pub({s}, [this](std::span<const std::byte> m) { w.write(m); }) {}
        void on_event(const exchange::Event& e) override { pub.on_event(e); }
        void on_command_end(Ts) override { pub.end_of_command(); }
    };
    Market m(seed);
    Tap tap(path, m.cfg.sym);
    m.sim->add_sink(&tap);
    m.sim->run_until(kHorizon);
    tap.w.flush();
}

// Every event of the other agents, without order ids (ours shifts the numbering). A trade against our order is kept:
// from then on the market has seen us.
struct OtherEvents final : exchange::EventSink {
    std::vector<std::tuple<Ts, int, Px, Qty>> v;
    void on_event(const exchange::Event& e) override {
        const bool trade = e.kind == exchange::Event::Kind::Trade;
        if (!trade && e.owner == 9000) return;
        v.emplace_back(e.ts, static_cast<int>(e.kind), trade ? e.trade.px : e.px, trade ? e.trade.qty : e.qty);
    }
};

// Time of the first event at which two streams differ (kHorizon + 1 if they never do).
Ts first_divergence(const OtherEvents& a, const OtherEvents& b) {
    const std::size_t n = std::min(a.v.size(), b.v.size());
    std::size_t i = 0;
    while (i < n && a.v[i] == b.v[i]) ++i;
    if (i == n && a.v.size() == b.v.size()) return kHorizon + 1;
    Ts t = kHorizon + 1;
    if (i < a.v.size()) t = std::min(t, std::get<0>(a.v[i]));
    if (i < b.v.size()) t = std::min(t, std::get<0>(b.v[i]));
    return t;
}

// Joins `back` ticks behind the touch with one lot, then does nothing: one order, one unambiguous queue position.
struct OneShot final : bt::Strategy {
    Ts at;
    Side side;
    Px bid = kNoPx, ask = kNoPx;
    OneShot(Ts t, Side s) : at(t), side(s) {}
    std::string name() const override { return "oneshot"; }
    void on_start(bt::OrderSink& o) override { o.set_timer(at, 1); }
    void on_book(const exchange::BookView& b, bt::OrderSink&) override { bid = b.best_bid(), ask = b.best_ask(); }
    void on_timer(std::uint64_t, bt::OrderSink& o) override {
        if (bid == kNoPx || ask == kNoPx) return;
        exchange::NewOrder n;
        n.sym = 1, n.side = side, n.qty = 1, n.px = side == Side::Buy ? bid - 2 : ask + 2;
        o.send(n);
    }
};

struct Tally {
    int runs = 0, sim_fills = 0, replay_fills = 0, replay_only = 0, sim_only = 0;
    int clean = 0, clean_fills = 0, impacted = 0, impacted_mismatch = 0;
    double gap = 0.0;
    std::uint64_t digest = 0;
};

// All runs of one seed: 6 entry times x 2 sides.
Tally run_seed(const std::string& dir, std::uint64_t seed) {
    Tally y;
    core::StateHasher h;
    const std::string path = dir + "/m" + std::to_string(seed) + ".itch";
    record(path, seed);
    OtherEvents alone;
    {
        Market m(seed);
        m.sim->add_sink(&alone);
        m.sim->run_until(kHorizon);
    }
    for (int k = 0; k < 6; ++k) {
        const Ts t0 = (90 + 60 * k) * kSec + 123'456'789;
        for (const Side side : {Side::Buy, Side::Sell}) {
            bt::RunConfig rc;
            rc.seed = seed, rc.start = 60 * kSec, rc.end = kHorizon;
            const auto lat = bt::constant_latency(100'000, 50'000, 50'000);
            Market m(seed);
            OtherEvents with;
            m.sim->add_sink(&with);
            OneShot a(t0, side), b(t0, side);
            const auto rs = bt::run_sim(rc, *m.sim, m.eng, 1, a, *lat);
            const auto rr = bt::run_replay(rc, path, 2, b, *lat, {bt::QueueModelKind::L3Fifo, 2.0});
            std::set<std::tuple<Ts, Px, int>> s, r;
            for (const auto& f : rs.fills) s.emplace(f.ts, f.px, static_cast<int>(f.side));
            for (const auto& f : rr.fills) r.emplace(f.ts, f.px, static_cast<int>(f.side));
            Ts first_fill = kHorizon + 1;
            if (!s.empty()) first_fill = std::min(first_fill, std::get<0>(*s.begin()));
            if (!r.empty()) first_fill = std::min(first_fill, std::get<0>(*r.begin()));
            const Ts diverged = first_divergence(with, alone);
            if (diverged > kHorizon || diverged > first_fill) {  // untouched market up to the fill
                ++y.clean, y.clean_fills += static_cast<int>(r.size());
                for (const auto& x : r) y.replay_only += s.count(x) == 0;
                for (const auto& x : s) y.sim_only += r.count(x) == 0;
            } else {
                ++y.impacted, y.impacted_mismatch += s != r;
            }
            ++y.runs, y.sim_fills += static_cast<int>(s.size()), y.replay_fills += static_cast<int>(r.size());
            y.gap += rr.final_pnl - rs.final_pnl;
            h.u64(rs.hash), h.u64(rr.hash);
        }
    }
    y.digest = h.digest();
    return y;
}
}  // namespace

TEST_CASE("I-4: sim and replay fills of a tiny passive order") {
    const itest::Scratch dir("i4");
    std::vector<Tally> per(kSeeds);
    qc::parallel_blocks(kSeeds, 4, [&](std::int64_t i) { per[i] = run_seed(dir.path, static_cast<std::uint64_t>(i + 1)); });
    Tally y;
    core::StateHasher h;
    for (const Tally& t : per) {
        y.runs += t.runs, y.sim_fills += t.sim_fills, y.replay_fills += t.replay_fills, y.replay_only += t.replay_only;
        y.sim_only += t.sim_only, y.clean += t.clean, y.clean_fills += t.clean_fills, y.impacted += t.impacted;
        y.impacted_mismatch += t.impacted_mismatch, y.gap += t.gap;
        h.u64(t.digest);
    }
    std::printf("I-4: %d runs, sim fills %d, replay fills %d; clean runs %d (%d replay fills, replay-only %d, sim-only %d); "
                "impacted runs %d, of which fills differ %d; mean PnL gap replay - sim %.3f\n",
                y.runs, y.sim_fills, y.replay_fills, y.clean, y.clean_fills, y.replay_only, y.sim_only, y.impacted,
                y.impacted_mismatch, y.gap / y.runs);
    CHECK(y.sim_fills > 0);
    CHECK(y.clean_fills >= 10);  // the exact check is not vacuous
    CHECK(y.replay_only == 0);
    CHECK(y.sim_only == 0);
    meridian::testing::soft_true("soft_I4_pnl_gap_small", y.gap / y.runs < 5.0 && y.gap / y.runs > -5.0, "impact + queue model gap");
    itest::write_digests("I-4", {{"runs", h.digest()}});
}
