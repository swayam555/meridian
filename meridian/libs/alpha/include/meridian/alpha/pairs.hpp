// Pairs trading on two simulated symbols (ARCHITECTURE 6.13): a Kalman hedge ratio on the mid prices, entry / exit /
// stop on the standardised innovation z = e / sqrt(S), market-order execution, run on backtest::run_sim_multi.
// PairMarket builds a cointegrated pair of simulated markets: a common random-walk target plus an OU spread, quoted
// by an anchor market maker inside two flow::MarketSim instances sharing one exchange::Engine.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "meridian/alpha/kalman.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/flow/market_sim.hpp"

namespace meridian::alpha {

struct PairsConfig {
    SymbolId y = 1, x = 2;
    double entry_z = 2.0, exit_z = 0.5, stop_z = 4.0;
    double kalman_delta = 1e-4;
    Qty unit = 5;             // lots of y per trade; x leg = max(1, round(beta * unit)) lots
    int warmup = 120;         // samples used for the initial OLS (alpha, beta, residual variance); no trades before
    Ts sample_ns = 1'000'000'000;  // the filter is updated on a timer, not on every book change
    double obs_var = -1.0;    // filter observation variance; <= 0: the warm-up OLS residual variance
    Ts flatten_at = 0;        // > 0: from this strategy time on, no entries and all positions are closed
};

// Signed positions come from the strategy's own fills, so tests can reconcile them with the venue's ledger.
class PairsStrategy final : public backtest::Strategy {
  public:
    explicit PairsStrategy(const PairsConfig&);  // throws std::invalid_argument on a bad config
    [[nodiscard]] std::string name() const override { return "pairs_kalman"; }
    void on_start(backtest::OrderSink&) override;
    void on_book_for(SymbolId, const exchange::BookView&, backtest::OrderSink&) override;
    void on_fill(const backtest::FillReport&, backtest::OrderSink&) override;
    void on_reject(ClientOrderId, exchange::Reject, backtest::OrderSink&) override;
    void on_cancel(ClientOrderId, backtest::OrderSink&) override;
    void on_timer(std::uint64_t, backtest::OrderSink&) override;

    [[nodiscard]] Qty position(SymbolId s) const { return s == cfg_.y ? pos_y_ : s == cfg_.x ? pos_x_ : 0; }
    [[nodiscard]] Cash cash() const { return cash_; }                   // tick-lots from fills
    [[nodiscard]] std::int64_t fees_micro() const { return fees_micro_; }
    [[nodiscard]] std::int64_t entries() const { return entries_; }
    [[nodiscard]] std::int64_t round_trips() const { return round_trips_; }
    [[nodiscard]] std::int64_t stops() const { return stops_; }
    [[nodiscard]] std::int64_t samples() const { return samples_; }
    [[nodiscard]] std::int64_t fills_seen() const { return fills_seen_; }
    [[nodiscard]] Qty lots_traded() const { return lots_traded_; }
    [[nodiscard]] double beta() const { return kf_ ? kf_->beta() : 0.0; }
    [[nodiscard]] double last_z() const { return last_z_; }

  private:
    enum class Mode { Flat, ShortSpread, LongSpread };
    void sample(backtest::OrderSink&);
    void decide(double z, backtest::OrderSink&);
    void reconcile(backtest::OrderSink&);
    void init_filter();

    PairsConfig cfg_;
    double mid_y_ = 0.0, mid_x_ = 0.0;
    bool have_y_ = false, have_x_ = false;
    std::vector<double> wy_, wx_;  // warm-up samples
    double y_ref_ = 0.0, x_ref_ = 0.0;
    std::unique_ptr<KalmanHedge> kf_;
    Mode mode_ = Mode::Flat;
    bool blocked_ = false;  // after a stop: wait until |z| < exit_z
    Qty tgt_y_ = 0, tgt_x_ = 0, pos_y_ = 0, pos_x_ = 0;
    std::map<ClientOrderId, SymbolId> sym_of_;
    std::set<ClientOrderId> live_;
    Cash cash_ = 0;
    std::int64_t fees_micro_ = 0, entries_ = 0, round_trips_ = 0, stops_ = 0, samples_ = 0, fills_seen_ = 0;
    Qty lots_traded_ = 0;
    double last_z_ = 0.0;
};

std::unique_ptr<backtest::Strategy> make_pairs_strategy(const PairsConfig&);

struct PairSimConfig {
    std::uint64_t seed = 1;
    Ts horizon = 3'600'000'000'000;
    SymbolId sym_y = 1, sym_x = 2;
    Px mid = 10'000;
    double beta = 1.5;                        // target_y - mid = beta (target_x - mid) + s
    double spread_sd_ticks = 12.0;            // stationary sd of the OU spread s
    double half_life_s = 20.0;                // half-life of s in seconds
    double common_vol_ticks_per_sqrt_s = 0.5; // volatility of the common random walk
    int zi_agents = 3;                        // zero-intelligence agents per symbol
    Qty quote_qty = 50;                       // lots per side of the anchor quotes
    Ts requote_ns = 50'000'000;
};

class PairMarket {
  public:
    explicit PairMarket(const PairSimConfig&);
    ~PairMarket();
    PairMarket(const PairMarket&) = delete;
    PairMarket& operator=(const PairMarket&) = delete;

    [[nodiscard]] exchange::Engine& engine();
    [[nodiscard]] flow::MarketSim& sim_y();
    [[nodiscard]] flow::MarketSim& sim_x();
    [[nodiscard]] std::vector<flow::MarketSim*> sims();  // {y, x}, the order backtest::run_sim_multi expects
    [[nodiscard]] const PairSimConfig& config() const;
    // The latent target prices (ticks) at time t: the quotes follow them to within about a tick.
    [[nodiscard]] double target_y(Ts t) const;
    [[nodiscard]] double target_x(Ts t) const;
    [[nodiscard]] double spread(Ts t) const;  // true OU spread s(t)

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::alpha
