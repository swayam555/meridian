#include "meridian/backtest/sweep.hpp"

#include <qc/parallel.hpp>

namespace meridian::backtest {

std::vector<BacktestResult> sweep(std::int64_t n_configs, unsigned threads,
                                  const std::function<BacktestResult(std::int64_t idx)>& run_one) {
    std::vector<BacktestResult> out(static_cast<std::size_t>(n_configs < 0 ? 0 : n_configs));
    qc::parallel_blocks(static_cast<std::int64_t>(out.size()), threads,
                        [&](std::int64_t i) { out[static_cast<std::size_t>(i)] = run_one(i); });
    return out;
}

}  // namespace meridian::backtest
