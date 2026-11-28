// Latency models (ARCHITECTURE 6.8). Draws come from the venue's own stream (make_stream(seed, 0, Latency)), so a run
// is a pure function of the seed.
#pragma once
#include <memory>

#include <qc/rng.hpp>

#include "meridian/core/types.hpp"

namespace meridian::backtest {

class LatencyModel {
  public:
    virtual ~LatencyModel() = default;
    virtual Ts order_entry(qc::RngStream&) = 0;  // strategy send -> exchange
    virtual Ts market_data(qc::RngStream&) = 0;  // exchange event -> strategy
    virtual Ts ack(qc::RngStream&) = 0;          // exchange response (ack, reject, cancel, fill) -> strategy
    // Guaranteed lower bounds of market_data / ack draws. The venues clamp every draw up to these (and to 1 ns for
    // order entry), and size their lock-step window with them: the larger the bound, the faster a simulated run.
    // The defaults (1 us) suit any model; constant_latency and lognormal_latency report their real floors.
    [[nodiscard]] virtual Ts min_market_data() const { return 1'000; }
    [[nodiscard]] virtual Ts min_ack() const { return 1'000; }
};

std::unique_ptr<LatencyModel> constant_latency(Ts entry, Ts md, Ts ack);
// median * exp(sigma * N(0,1)), never below `floor`. The ack delay uses the order-entry distribution.
std::unique_ptr<LatencyModel> lognormal_latency(Ts median_entry, double sigma, Ts median_md, double sigma_md, Ts floor);

}  // namespace meridian::backtest
