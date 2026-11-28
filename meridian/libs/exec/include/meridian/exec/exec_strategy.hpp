// Parent-order execution on a backtest venue: TWAP, VWAP, POV, Almgren-Chriss and Obizhaeva-Wang schedules.
//
// The parent order of `qty` lots is cut into `slices` child slots at start + k (end - start) / slices. Every slot
// the strategy sends what the schedule says should be done by then, minus what is filled or still working.
//   limit_offset_ticks == 0: market IOC children.
//   limit_offset_ticks  > 0: a passive limit at the own-side touch minus (offset - 1) ticks, cancelled and replaced
//                            at the next slot (unfilled lots are carried forward).
// At `end`, working children are cancelled and, if cross_at_end, the remainder is sent as market IOC (up to 3
// tries, so an empty book cannot loop). The strategy never sends more than qty in total.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "meridian/backtest/strategy.hpp"
#include "meridian/exec/schedules.hpp"
#include "meridian/exec/shortfall.hpp"

namespace meridian::exec {

struct ExecConfig {
    enum class Algo { Twap, Vwap, Pov, Ac, Ow } algo = Algo::Twap;
    Side side = Side::Buy;
    Qty qty = 0;
    Ts start = 0, end = 0;  // absolute strategy-clock times
    int slices = 10;
    double ac_lambda = 0.0;  // Almgren-Chriss risk aversion; sigma, eta, gamma below are in ticks / lots / seconds
    PovConfig pov;
    int limit_offset_ticks = 0;
    bool cross_at_end = true;
    // extras
    std::vector<double> volume_profile;           // Vwap: one weight per slice (empty = uniform)
    double ac_sigma = 0.1, ac_eta = 0.01, ac_gamma = 0.0;  // ticks/sqrt(s), ticks per (lot/s), ticks per lot
    double ow_rho = 0.0;                          // 1/s; 0 means 1 / (end - start in seconds)
    std::uint32_t own_owner = 9000;               // its trades are left out of the POV volume
};

class ExecStrategy final : public backtest::Strategy {
  public:
    ExecStrategy(const ExecConfig&, SymbolId);  // throws std::invalid_argument on a bad config
    [[nodiscard]] std::string name() const override;
    void on_start(backtest::OrderSink&) override;
    void on_book_for(SymbolId, const exchange::BookView&, backtest::OrderSink&) override;
    void on_trade(const exchange::Trade&, backtest::OrderSink&) override;
    void on_fill(const backtest::FillReport&, backtest::OrderSink&) override;
    void on_reject(ClientOrderId, exchange::Reject, backtest::OrderSink&) override;
    void on_cancel(ClientOrderId, backtest::OrderSink&) override;
    void on_timer(std::uint64_t tag, backtest::OrderSink&) override;
    void on_end(backtest::OrderSink&) override;

    [[nodiscard]] Qty filled() const noexcept { return filled_; }
    [[nodiscard]] const std::vector<backtest::FillReport>& fills() const noexcept { return fills_; }
    [[nodiscard]] const std::vector<Qty>& slice_targets() const noexcept { return slice_; }
    [[nodiscard]] Px decision_px() const noexcept { return decision_; }
    [[nodiscard]] Px arrival_px() const noexcept { return arrival_; }
    [[nodiscard]] Px end_px() const noexcept { return last_mid_; }
    [[nodiscard]] IsBreakdown shortfall() const;

  private:
    struct Child {
        Qty remaining = 0;
        bool passive = false, cancelling = false;
    };
    [[nodiscard]] Qty outstanding(bool live_only) const;
    void send_child(Qty q, backtest::OrderSink&);
    void settle(backtest::OrderSink&);

    ExecConfig c_;
    SymbolId sym_;
    std::vector<Qty> slice_, cum_;
    std::map<ClientOrderId, Child> kids_;
    std::vector<backtest::FillReport> fills_;
    Qty filled_ = 0, observed_ = 0;
    Px bid_ = kNoPx, ask_ = kNoPx, decision_ = kNoPx, arrival_ = kNoPx, last_mid_ = kNoPx;
    bool ending_ = false;
    int cross_tries_ = 0;
};

[[nodiscard]] std::unique_ptr<backtest::Strategy> make_exec_strategy(const ExecConfig&, SymbolId);

}  // namespace meridian::exec
