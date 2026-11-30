#include "meridian/mm/mm_experiment.hpp"

#include <memory>
#include <stdexcept>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"

namespace meridian::mm {
namespace {
constexpr SymbolId kSym = 1;

// Same latency for every run: entry 200 us, market data 300 us, ack from the entry distribution, floor 100 us.
std::unique_ptr<backtest::LatencyModel> latency() { return backtest::lognormal_latency(200'000, 0.3, 300'000, 0.3, 100'000); }

backtest::BacktestResult run_strategy(backtest::Strategy& strat, std::uint64_t seed, Ts burn, Ts run, Ts sample, bool zi) {
    if (burn < 0 || run < 1) throw std::invalid_argument("mm experiment: bad burn / run");
    exchange::Engine eng({1u << 16});
    flow::SimConfig sc;
    sc.seed = seed, sc.horizon = burn + run, sc.sym = flow::sim_symbol(kSym);
    flow::MarketSim sim(sc, eng);
    if (zi) {
        for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    } else {
        sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
        sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    }
    backtest::RunConfig cfg;
    cfg.seed = seed, cfg.start = burn, cfg.end = burn + run, cfg.equity_sample_ns = sample;
    const auto lat = latency();
    return backtest::run_sim(cfg, sim, eng, kSym, strat, *lat);
}
}  // namespace

RunSummary run_mm(const RunSpec& s) {
    MmStrategy strat(s.cfg, kSym);
    const backtest::BacktestResult r = run_strategy(strat, s.seed, s.burn_ns, s.run_ns, s.equity_sample_ns, s.zi_market);
    RunSummary out;
    out.pnl = r.final_pnl, out.st = strat.stats(), out.fills = static_cast<std::int64_t>(r.fills.size()), out.rejects = r.rejects;
    out.hash = r.hash;
    out.equity.reserve(r.equity.size());
    for (const auto& [t, e] : r.equity) out.equity.push_back(e);
    return out;
}

std::vector<RunSummary> run_mm_batch(const std::vector<RunSpec>& specs, unsigned threads) {
    std::vector<RunSummary> out(specs.size());
    // The summaries are written straight into disjoint slots; sweep() only provides the scheduling.
    (void)backtest::sweep(static_cast<std::int64_t>(specs.size()), threads, [&](std::int64_t i) {
        out[static_cast<std::size_t>(i)] = run_mm(specs[static_cast<std::size_t>(i)]);
        return backtest::BacktestResult{};
    });
    return out;
}

Calibration calibrate_intensity(const CalibrationSpec& c, unsigned threads) {
    if (c.seeds.empty()) throw std::invalid_argument("calibrate_intensity: no seeds");
    std::vector<std::vector<ProbeBucket>> per(c.seeds.size());
    (void)backtest::sweep(static_cast<std::int64_t>(c.seeds.size()), threads, [&](std::int64_t i) {
        DepthProbe probe(c.probe, kSym);
        (void)run_strategy(probe, c.seeds[static_cast<std::size_t>(i)], c.burn_ns, c.run_ns, 60'000'000'000, false);
        per[static_cast<std::size_t>(i)] = probe.buckets();
        return backtest::BacktestResult{};
    });
    Calibration out;
    out.pooled.assign(static_cast<std::size_t>(c.probe.max_depth), ProbeBucket{});
    for (const auto& p : per)  // seed order, so the sums do not depend on threads
        for (std::size_t d = 0; d < p.size(); ++d) {
            out.pooled[d].depth_sum += p[d].depth_sum, out.pooled[d].exposure_s += p[d].exposure_s;
            out.pooled[d].fills += p[d].fills, out.pooled[d].orders += p[d].orders;
        }
    out.fit = fit_probe_buckets(out.pooled);
    return out;
}

}  // namespace meridian::mm
