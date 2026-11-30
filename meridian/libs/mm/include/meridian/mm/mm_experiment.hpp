// The market-making experiment rig: one MmStrategy (or depth probe) in a SimVenue against the latent liquidity crowd
// (flow::LatentCrowd + flow::NoiseTaker, default configs), plus the batch runner and the (A, k) calibration used by
// mer_mm and test_mm_experiment_slow. Every run owns its engine, simulator and strategy, so a batch is a pure function
// of its specs for any thread count.
#pragma once
#include <cstdint>
#include <vector>

#include "meridian/backtest/strategy.hpp"
#include "meridian/mm/estimators.hpp"
#include "meridian/mm/mm_strategy.hpp"

namespace meridian::mm {

struct RunSpec {
    MmConfig cfg;
    std::uint64_t seed = 1;
    Ts burn_ns = 1'800'000'000'000;   // the market alone (the latent crowd's memory time is 600 s)
    Ts run_ns = 3'600'000'000'000;    // the strategy lives this long after the burn-in
    Ts equity_sample_ns = 60'000'000'000;
    bool zi_market = false;           // a small ZI crowd instead of the latent one (fast tests)
};

struct RunSummary {
    double pnl = 0.0;                 // equity at the end, marked to mid, tick-lots
    MmStats st;
    std::int64_t fills = 0, rejects = 0;
    std::vector<double> equity;       // sampled every equity_sample_ns
    std::uint64_t hash = 0;           // backtest determinism fingerprint
};

[[nodiscard]] RunSummary run_mm(const RunSpec&);
// Result i for spec i, bit-identical for any `threads`.
[[nodiscard]] std::vector<RunSummary> run_mm_batch(const std::vector<RunSpec>&, unsigned threads);

struct CalibrationSpec {
    std::vector<std::uint64_t> seeds{101, 102, 103, 104};
    Ts burn_ns = 1'800'000'000'000, run_ns = 3'600'000'000'000;
    ProbeConfig probe;
};
struct Calibration {
    IntensityFit fit;                 // A per resting order per second, k per tick
    std::vector<ProbeBucket> pooled;  // per requested depth
};
// Runs the probe on each seed (in parallel) and fits lambda(delta) = A exp(-k delta) to the pooled buckets.
[[nodiscard]] Calibration calibrate_intensity(const CalibrationSpec&, unsigned threads);

}  // namespace meridian::mm
