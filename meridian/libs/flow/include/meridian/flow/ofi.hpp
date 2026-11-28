// Order flow imbalance of the best quotes (Cont, Kukanov and Stoikov 2014), accumulated over time buckets.
#pragma once
#include <cstdint>
#include <vector>

#include "meridian/exchange/engine.hpp"
#include "meridian/flow/agent.hpp"

namespace meridian::flow {

struct OfiSample {
    Ts t0 = 0, t1 = 0;
    double ofi = 0.0;        // lots
    double dmid_ticks = 0.0; // mid change over the bucket
    double depth = 0.0;      // mean of (best bid qty + best ask qty) / 2 over the observations in the bucket
};

// The book is read at command boundaries (MarketSim calls on_command_end; other drivers must call it too).
// Per observation: e = q_b 1{P_b >= P_b'} - q_b' 1{P_b <= P_b'} - q_a 1{P_a <= P_a'} + q_a' 1{P_a >= P_a'},
// primes denoting the previous observation. Observations with an empty side are skipped.
class OfiAccumulator final : public CommandBoundarySink {
  public:
    OfiAccumulator(SymbolId, const exchange::Engine&, Ts bucket);  // throws std::invalid_argument if bucket < 1
    void on_event(const exchange::Event&) override {}
    void on_command_end(Ts ts) override;
    [[nodiscard]] std::vector<OfiSample> samples() const { return done_; }  // finished buckets only

  private:
    struct Top {
        Px bid = 0, ask = 0;
        Qty bq = 0, aq = 0;
        [[nodiscard]] double mid() const { return 0.5 * static_cast<double>(bid + ask); }
    };
    void close_bucket();

    SymbolId sym_;
    const exchange::Engine& engine_;
    Ts bucket_;
    std::vector<OfiSample> done_;
    Top prev_;
    bool ready_ = false;
    std::int64_t k_ = 0, n_obs_ = 0;
    double ofi_ = 0.0, depth_sum_ = 0.0, mid_start_ = 0.0;
};

struct OfiRegression {
    double beta = 0.0, se = 0.0, r2 = 0.0;
    std::int64_t n = 0;
};
// OLS with intercept of dmid on ofi. Returns zeros (with n) if there are fewer than 3 samples or ofi is constant.
OfiRegression ofi_regress(const std::vector<OfiSample>&);

}  // namespace meridian::flow
