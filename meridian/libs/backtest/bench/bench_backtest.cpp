// mer_bench_backtest [--quick] [--out FILE]: sim_venue_events (ns per simulated command, ZI crowd + demo_mm_naive),
// replay_venue_events (ns per ITCH message with a market maker on L3Fifo) and queue_model_apply (ns per model call).
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "meridian/backtest/queue_model.hpp"
#include "meridian/backtest/replay_venue.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/core/bench.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;

namespace {
constexpr Ts kSec = 1'000'000'000;

void report(const std::string& out, const char* name, const core::BenchStats& s) {
    std::printf("%-20s p50=%8.1f ns  p90=%8.1f  p99=%8.1f  %7.2f Mops/s\n", name, s.ns_per_op_p50, s.ns_per_op_p90,
                s.ns_per_op_p99, s.mops);
    core::bench_write_csv(out, name, s);
}

void crowd(flow::MarketSim& sim) {
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
}

struct Tap final : flow::CommandBoundarySink {
    feed::ItchFileWriter w;
    feed::ItchPublisher pub;
    std::uint64_t n = 0;
    Tap(const std::string& path, const std::vector<ex::SymbolSpec>& s)
        : w(path), pub(s, [this](std::span<const std::byte> m) { w.write(m), ++n; }) {}
    void on_event(const ex::Event& e) override { pub.on_event(e); }
    void on_command_end(Ts) override { pub.end_of_command(); }
};
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_backtest.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);
    const Ts horizon = (quick ? 300 : 1800) * kSec;
    {  // simulated venue: ns per engine command driven through run_sim (includes the market itself)
        std::uint64_t cmds = 0;
        const auto s = core::bench_batched(
            [&](std::int64_t) {
                ex::Engine eng({1u << 16});
                flow::SimConfig sc;
                sc.seed = 3, sc.horizon = horizon, sc.sym = flow::sim_symbol();
                flow::MarketSim sim(sc, eng);
                crowd(sim);
                auto mm = bt::make_demo_mm_naive({}, 1);
                auto lat = bt::constant_latency(100'000, 50'000, 50'000);
                bt::RunConfig cfg;
                cfg.seed = 3, cfg.start = 10 * kSec, cfg.end = horizon;
                const auto r = bt::run_sim(cfg, sim, eng, 1, *mm, *lat);
                cmds = sim.commands();
                core::bench_keep(r.hash);
            },
            1, quick ? 3 : 8, 1);
        // ns per run -> ns per command
        core::BenchStats per = s;
        per.ns_per_op_p50 /= static_cast<double>(cmds), per.ns_per_op_p90 /= static_cast<double>(cmds);
        per.ns_per_op_p99 /= static_cast<double>(cmds), per.mops *= static_cast<double>(cmds), per.batch_size = static_cast<std::int64_t>(cmds);
        report(out, "sim_venue_events", per);
    }
    {  // replay venue: ns per ITCH message
        const std::string path = "bench_backtest.itch";
        std::uint64_t msgs = 0;
        {
            ex::Engine eng({1u << 16});
            flow::SimConfig sc;
            sc.seed = 3, sc.horizon = horizon, sc.sym = flow::sim_symbol();
            flow::MarketSim sim(sc, eng);
            crowd(sim);
            Tap tap(path, {sc.sym});
            sim.add_sink(&tap);
            sim.run_until(horizon);
            tap.pub.end_of_command();
            msgs = tap.n;
        }
        const auto s = core::bench_batched(
            [&](std::int64_t) {
                auto mm = bt::make_demo_mm_naive({}, 1);
                auto lat = bt::constant_latency(100'000, 50'000, 50'000);
                bt::RunConfig cfg;
                cfg.seed = 3, cfg.start = 10 * kSec, cfg.end = horizon;
                const auto r = bt::run_replay(cfg, path, 2, *mm, *lat, {bt::QueueModelKind::L3Fifo, 2.0});
                core::bench_keep(r.hash);
            },
            1, quick ? 3 : 8, 1);
        core::BenchStats per = s;
        per.ns_per_op_p50 /= static_cast<double>(msgs), per.ns_per_op_p90 /= static_cast<double>(msgs);
        per.ns_per_op_p99 /= static_cast<double>(msgs), per.mops *= static_cast<double>(msgs), per.batch_size = static_cast<std::int64_t>(msgs);
        report(out, "replay_venue_events", per);
    }
    {  // queue model calls: a mix of trade, decrease and join on a probabilistic model
        auto m = bt::make_queue_model({bt::QueueModelKind::ProbPower, 2.0});
        auto rng = core::make_stream(1, 0, core::RngPurpose::QueueModel);
        std::int64_t front = 100;
        const auto s = core::bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) {
                    if (front < 20) m->on_new(front, 200);
                    m->on_level_decrease(front, 150, 7 + (i & 7), rng);
                    m->on_trade_at_level(front, 1);
                }
                core::bench_keep(front);
            },
            100'000, quick ? 40 : 300, 20);
        report(out, "queue_model_apply", s);
    }
    return 0;
}
