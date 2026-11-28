// ReplayVenue: the market is an ITCH file rebuilt by feed::L3BookBuilder. Strategy orders are virtual: they never
// change the market (no impact) and are filled by a queue model. Taker orders walk the replayed displayed book.
// Symbol of the strategy = locate - 1. Messages with equal timestamps are one market-data group.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/queue_model.hpp"
#include "meridian/backtest/strategy.hpp"

namespace meridian::backtest {

class ReplayVenue {
  public:
    ReplayVenue(const RunConfig&, std::uint16_t locate, Strategy&, LatencyModel&, const QueueModelConfig&);
    ~ReplayVenue();
    ReplayVenue(const ReplayVenue&) = delete;
    ReplayVenue& operator=(const ReplayVenue&) = delete;

    BacktestResult run(const std::string& itch_path);  // std::invalid_argument if the file cannot be opened
    // Lots ahead of a live resting order of ours; -1 if it is not resting (diagnostics and tests).
    [[nodiscard]] std::int64_t queue_front(ClientOrderId) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

BacktestResult run_replay(const RunConfig&, const std::string& itch_path, std::uint16_t locate, Strategy&,
                          LatencyModel&, const QueueModelConfig&);

}  // namespace meridian::backtest
