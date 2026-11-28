// Parameter sweeps: independent runs in parallel, results by index (ARCHITECTURE 6.8).
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "meridian/backtest/strategy.hpp"

namespace meridian::backtest {

// run_one(i) must be self-contained (own engine, sim and strategy). Result i lands in slot i whatever `threads` is,
// so the output is bit-identical for any thread count. The first exception thrown by run_one is rethrown.
std::vector<BacktestResult> sweep(std::int64_t n_configs, unsigned threads,
                                  const std::function<BacktestResult(std::int64_t idx)>& run_one);

}  // namespace meridian::backtest
