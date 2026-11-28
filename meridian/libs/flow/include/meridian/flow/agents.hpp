// Background agents: Santa Fe zero intelligence, noise (market order) takers and a fundamental trader.
#pragma once
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include "meridian/core/config.hpp"
#include "meridian/flow/agent.hpp"

namespace meridian::flow {

namespace detail {
// Ids of an agent's resting limit orders: O(log n) update, O(1) uniform pick, deterministic.
class LiveOrders {
  public:
    void add(OrderId id);
    void remove(OrderId id);
    [[nodiscard]] std::size_t size() const noexcept { return ids_.size(); }
    [[nodiscard]] OrderId at(std::size_t i) const { return ids_[i]; }
    // Applies Accepted / Trade / Cancelled events of the owner `self`.
    void on_event(const exchange::Event& e, OwnerId self);

  private:
    std::vector<OrderId> ids_;
    std::map<OrderId, std::size_t> pos_;
};
}  // namespace detail

// Smith-Farmer / Santa Fe zero intelligence. limit_rate and market_rate are per second PER SIDE; cancel_rate is per
// second per resting order. A limit buy is placed k ticks below the best ask (sell: above the best bid) with
// k uniform in 1..max_depth_ticks, so it never crosses.
struct ZiConfig {
    double limit_rate = 5.0, market_rate = 1.0, cancel_rate = 0.1;
    int max_depth_ticks = 10;
    Qty size = 1;
};

class ZiAgent final : public Agent {
  public:
    ZiAgent(std::uint32_t id, const ZiConfig&);  // throws std::invalid_argument on a bad config
    std::uint32_t id() const override { return id_; }
    Ts next_wakeup(Ts now, qc::RngStream&) override;
    void act(const AgentContext&, std::vector<exchange::Command>& out) override;
    void on_event(const exchange::Event& e) override { live_.on_event(e, id_); }
    [[nodiscard]] std::size_t live_orders() const noexcept { return live_.size(); }

  private:
    [[nodiscard]] double total_rate() const noexcept;
    std::uint32_t id_;
    ZiConfig cfg_;
    double sched_rate_ = 0.0;  // rate used to draw the pending wake-up
    detail::LiveOrders live_;
};

// Market orders from a Poisson clock (branching = 0) or a self-exciting Hawkes clock with exponential kernel:
// lambda(t) = mu + sum alpha e^{-beta (t - t_k)}, alpha = branching * beta, mu = rate * (1 - branching), so `rate`
// is always the stationary orders per second.
struct NoiseTakerConfig {
    double rate = 0.2;
    Qty min_size = 1, max_size = 5;  // uniform
    double branching = 0.0, beta = 1.0;
    double buy_prob = 0.5;
};

class NoiseTaker final : public Agent {
  public:
    NoiseTaker(std::uint32_t id, const NoiseTakerConfig&);
    std::uint32_t id() const override { return id_; }
    Ts next_wakeup(Ts now, qc::RngStream&) override;
    void act(const AgentContext&, std::vector<exchange::Command>& out) override;

  private:
    std::uint32_t id_;
    NoiseTakerConfig cfg_;
    double excite_ = 0.0;  // excitation just after time at_
    Ts at_ = 0;
};

// At Poisson times, sends an IOC limit at the fundamental when the opposite best is at least threshold_ticks
// better than the fundamental.
struct FundamentalTraderConfig {
    double rate = 1.0;
    Px threshold_ticks = 2;
    Qty size = 1;
};

class FundamentalTrader final : public Agent {
  public:
    FundamentalTrader(std::uint32_t id, const FundamentalTraderConfig&);
    std::uint32_t id() const override { return id_; }
    Ts next_wakeup(Ts now, qc::RngStream&) override;
    void act(const AgentContext&, std::vector<exchange::Command>& out) override;

  private:
    std::uint32_t id_;
    FundamentalTraderConfig cfg_;
};

// kind: "zi", "noise", "fundamental", "latent"; keys are the config field names, missing keys keep the defaults.
// Throws std::invalid_argument on an unknown kind or a bad value.
std::unique_ptr<Agent> make_agent(std::string_view kind, std::uint32_t id, const core::Config&);

}  // namespace meridian::flow
