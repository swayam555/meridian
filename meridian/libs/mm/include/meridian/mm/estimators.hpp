// Parameter estimators for the market-making models: online volatility (EWMA), the fill-intensity fit
// lambda(delta) = A exp(-k delta), and a depth probe that measures fill rate against depth on a simulated market.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "meridian/backtest/strategy.hpp"

namespace meridian::mm {

// sigma^2 = (sum of exp-decayed squared mid changes) / (sum of exp-decayed elapsed time), in price units^2 per second.
// A prior of `prior_s` seconds at sigma0 is the initial state, so sigma() is defined before any data and fades as data
// arrive. Decay is by elapsed time (halflife_s), so the estimate does not depend on how often it is called.
class EwmaVol {
  public:
    EwmaVol(double halflife_s, double sigma0, double prior_s);  // throws std::invalid_argument unless all > 0
    void update(Ts ts_ns, double mid);                          // time must not go backwards (ignored if it does)
    [[nodiscard]] double sigma() const;                        // sqrt(variance()), per sqrt(second)
    [[nodiscard]] double variance() const;

  private:
    double decay_per_s_, num_, den_, last_mid_ = 0.0;
    Ts last_ts_ = 0;
    bool started_ = false;
};

struct IntensityFit {
    double A, k, se_k;
    std::int64_t n;  // points used
};
// Log-linear least squares of ln(fill_rate) on depth: ln lambda = ln A - k delta. Points with a non-positive rate are
// dropped. se_k is the OLS slope standard error from the residuals. Throws std::invalid_argument on a size mismatch or
// fewer than 3 usable points or no depth variation.
[[nodiscard]] IntensityFit fit_intensity(const std::vector<double>& depth_ticks, const std::vector<double>& fill_rate);
// Same model from counts: rate_i = fills_i / exposure_i with Var(ln rate_i) = 1/fills_i (Poisson), weighted least
// squares with weights fills_i; se_k = 1/sqrt(sum w (x - xbar)^2). Points with fills_i < 1 are dropped.
[[nodiscard]] IntensityFit fit_intensity_counts(const std::vector<double>& depth_ticks, const std::vector<double>& fills,
                                                const std::vector<double>& exposure_s);

struct ProbeConfig {
    int max_depth = 8;               // probes sit at depth 1..max_depth ticks from the mid, cycling
    Qty size = 1;
    Ts dwell_ns = 2'000'000'000;     // each probe pair lives this long, then is cancelled and the next depth starts
};
struct ProbeBucket {
    double depth_sum = 0.0, exposure_s = 0.0, fills = 0.0, orders = 0.0;  // per requested depth, both sides pooled
};
// Post-only one-lot probes on both sides at a cycling depth. Exposure of a probe is the time from its ack to its
// cancel request (or to its fill). Fill counts are fill reports, so a probe filled in two parts counts twice.
class DepthProbe final : public backtest::Strategy {
  public:
    DepthProbe(const ProbeConfig&, SymbolId);
    [[nodiscard]] std::string name() const override { return "mm_depth_probe"; }
    void on_start(backtest::OrderSink&) override;
    void on_book_for(SymbolId, const exchange::BookView&, backtest::OrderSink&) override;
    void on_ack(ClientOrderId, OrderId, backtest::OrderSink&) override;
    void on_reject(ClientOrderId, exchange::Reject, backtest::OrderSink&) override;
    void on_cancel(ClientOrderId, backtest::OrderSink&) override;
    void on_fill(const backtest::FillReport&, backtest::OrderSink&) override;
    void on_timer(std::uint64_t, backtest::OrderSink&) override;
    void on_end(backtest::OrderSink&) override;
    // Index d-1 is requested depth d. Seconds are exposure per side summed over both sides.
    [[nodiscard]] const std::vector<ProbeBucket>& buckets() const noexcept { return buckets_; }

  private:
    struct Probe {
        ClientOrderId cl = 0;
        int bucket = 0;
        double depth = 0.0;
        Ts acked = -1;
        bool live = false;  // sent, not yet cancelled / filled / rejected
    };
    Probe* find(ClientOrderId);
    void close_all(Ts now, backtest::OrderSink*);
    ProbeConfig cfg_;
    SymbolId sym_;
    std::vector<ProbeBucket> buckets_;
    std::vector<Probe> probes_;
    double mid_ = 0.0;
    bool have_mid_ = false;
    int next_depth_ = 1;
};

// Pools several probe runs and fits A (per second per side) and k (per tick): returns the counts fit over depths with
// at least 5 pooled fills. Throws std::invalid_argument if fewer than 3 depths qualify.
[[nodiscard]] IntensityFit fit_probe_buckets(const std::vector<ProbeBucket>& pooled);

}  // namespace meridian::mm
