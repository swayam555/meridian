// mer_bench_flow [--quick] [--out FILE]: simulator event throughput (ZI crowd, ns per command) and Hawkes
// simulation (ns per event of a 1-D process with about 1e6 events). Rows go to FILE (default bench_flow.csv).
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "meridian/core/bench.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/hawkes.hpp"
#include "meridian/flow/market_sim.hpp"

using namespace meridian;
using namespace meridian::flow;

namespace {
void report(const std::string& out, const char* name, const core::BenchStats& s) {
    std::printf("%-18s p50=%8.1f ns  p90=%8.1f  p99=%8.1f  %7.2f Mops/s\n", name, s.ns_per_op_p50, s.ns_per_op_p90,
                s.ns_per_op_p99, s.mops);
    core::bench_write_csv(out, name, s);
}
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_flow.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);
    {
        exchange::Engine eng({1u << 16});
        SimConfig cfg;
        cfg.horizon = kNever;
        cfg.sym = sim_symbol();
        MarketSim sim(cfg, eng);
        sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
        const auto s = core::bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) sim.step();
            },
            1024, quick ? 60 : 600, 20);
        report(out, "sim_events", s);
        std::printf("  (%llu events, %llu commands)\n", static_cast<unsigned long long>(sim.events()),
                    static_cast<unsigned long long>(sim.commands()));
    }
    {
        HawkesParams p;
        p.mu = {1.0};
        p.alpha = numerics::Mat(1, 1);
        p.alpha(0, 0) = 0.5;
        p.beta = numerics::Mat(1, 1);
        p.beta(0, 0) = 1.0;
        std::uint64_t stream = 0;
        std::size_t events = 0;
        constexpr std::int64_t kEvents = 1'000'000;  // nominal; T = 5e5 at a stationary rate of 2
        const auto s = core::bench_batched(
            [&](std::int64_t) {
                qc::RngStream rng(7, stream++, 4);
                events = simulate_hawkes(p, 5e5, rng).size();
                core::bench_keep(events);
            },
            kEvents, quick ? 2 : 15, 1);
        report(out, "hawkes_sim_1e6", s);
        std::printf("  (%zu events in the last run)\n", events);
    }
    return 0;
}
