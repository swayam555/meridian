// Market-making strategy for the backtest venues: one post-only quote per side, model in {Symmetric, AS, GLFT}.
//
// Units: prices in ticks, time in seconds, so k is per tick, A per second, sigma in ticks per sqrt(second).
// Inventory q = position / size (order-size units); max_inv is in LOTS, so the bound is |position| <= max_inv exactly:
// a side is quoted only if filling it in full keeps the position within the bound, and at most one order rests per
// side, so no fill can break it.
//   Symmetric: bid / ask = mid -/+ S/2 with S = gamma sigma^2 H + (2/gamma) ln(1 + gamma/k)  (the AS spread, no skew)
//   AS:        the same S, centred on the reservation price mid - q gamma sigma^2 H    (H = horizon_s, held fixed)
//   GLFT:      mid - c1 - (2q+1)/2 c2 and mid + c1 - (2q-1)/2 c2 (closed form, Q = max_inv / size)
// sigma is the EwmaVol of the mid. Quotes are rounded outward (bid down, ask up) to the tick, kept at least
// min_half_spread_ticks from the mid and one tick inside the opposite touch. Re-quoting moves a resting order with
// modify when its target changed by a tick, at most once per requote_ns.
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "meridian/backtest/strategy.hpp"
#include "meridian/mm/estimators.hpp"

namespace meridian::mm {

struct MmConfig {
    enum class Model { Symmetric, AvellanedaStoikov, Glft } model = Model::Symmetric;
    double gamma = 0.1;                 // risk aversion, per tick
    int max_inv = 10;                   // lots
    Qty size = 1;                       // lots per quote
    Ts requote_ns = 100'000'000;
    double sigma_est_halflife_s = 300.0;
    double k = 0.5, A = 0.3;            // intensity parameters (per tick, per second)
    int min_half_spread_ticks = 1;
    // Extensions of ARCHITECTURE 6.11 (defaults keep the struct usable as written there).
    double horizon_s = 60.0;            // (T - t) used by Symmetric and AS
    double sigma0 = 0.3;                // prior volatility before data (ticks per sqrt(s))
};

struct MmStats {
    std::int64_t fills = 0, lots = 0, orders = 0, post_only_rejects = 0, unknown_order_rejects = 0, other_rejects = 0, modifies = 0, cancels = 0;
    double mean_q = 0, sd_q = 0, mean_abs_q = 0;  // time-weighted over [start, end], in lots
    Qty max_abs_q = 0;
    double markout_1s = 0, markout_10s = 0;       // mean over fills of side * (mid after - fill px), ticks per lot
    std::int64_t markout_1s_n = 0, markout_10s_n = 0;
    double sigma_final = 0;
};

class MmStrategy final : public backtest::Strategy {
  public:
    MmStrategy(const MmConfig&, SymbolId);  // throws std::invalid_argument on a bad config
    [[nodiscard]] std::string name() const override;
    void on_start(backtest::OrderSink&) override;
    void on_book_for(SymbolId, const exchange::BookView&, backtest::OrderSink&) override;
    void on_fill(const backtest::FillReport&, backtest::OrderSink&) override;
    void on_ack(ClientOrderId, OrderId, backtest::OrderSink&) override;
    void on_reject(ClientOrderId, exchange::Reject, backtest::OrderSink&) override;
    void on_cancel(ClientOrderId, backtest::OrderSink&) override;
    void on_end(backtest::OrderSink&) override;

    [[nodiscard]] Qty position() const noexcept { return pos_; }
    [[nodiscard]] const MmStats& stats() const noexcept { return st_; }  // time averages are final after on_end
    [[nodiscard]] const MmConfig& config() const noexcept { return cfg_; }

  private:
    enum class St : std::uint8_t { Idle, Pending, Live, Modifying, Cancelling };
    struct Slot {
        ClientOrderId cl = 0;
        St st = St::Idle;
        Px px = 0, want = 0;
        Qty leaves = 0;
    };
    struct Pending {
        Ts ts;
        double px, sign;
    };
    Slot& slot(Side s) { return slot_[s == Side::Buy ? 0 : 1]; }
    Slot* by_cl(ClientOrderId);
    void advance(Ts now);
    void refresh(Side, bool quote, Px target, Ts now, backtest::OrderSink&);
    void markouts(Ts now, double mid);

    MmConfig cfg_;
    SymbolId sym_;
    EwmaVol vol_;
    Slot slot_[2];
    Qty pos_ = 0;
    Ts start_ = 0, last_ts_ = 0, last_quote_ = -1;
    bool started_ = false;
    double area_ = 0, area2_ = 0, area_abs_ = 0, span_ = 0;
    std::vector<Pending> fills_;
    std::size_t m1_ = 0, m10_ = 0;
    double mo1_sum_ = 0, mo10_sum_ = 0;
    MmStats st_;
};

[[nodiscard]] std::unique_ptr<backtest::Strategy> make_mm_strategy(const MmConfig&, SymbolId);

}  // namespace meridian::mm
