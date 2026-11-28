// Latent liquidity crowd, after Donier, Bonart, Mastromatteo and Bouchaud (2015), qualitatively.
//
// Mechanism. At every distance x = 1..max_ticks (ticks) from the anchor (the rounded fundamental) there are latent
// sell intentions at anchor + x and latent buy intentions at anchor - x, with a stationary mean volume of
// density_slope * x lots. Each unit (`unit` lots) is renewed at refresh_rate: it disappears at that rate and new
// ones are born at rate refresh_rate * (stationary count), so an untouched level is Poisson(density_slope*x/unit)
// and a consumed level recovers with memory time 1/refresh_rate. Intentions within reveal_ticks of the best price
// of their side are posted as ordinary limit orders; those left more than reveal_ticks + 1 behind are withdrawn
// (if still whole). cancel_rate is an extra death rate of posted orders only. The whole latent book moves rigidly
// with the fundamental (common news): the anchor follows it with a 0.75 tick hysteresis and posted orders are
// cancelled and re-posted at the shifted price.
//
// Regime the defaults are meant for (chosen from the mechanism before any impact run, not calibrated or tuned):
// memory time 600 s, long against a metaorder of a few minutes; liquidity revealed near the price; a diffusive
// fundamental of 0.1 tick/sqrt(s). With NoiseTakerConfig defaults (about 0.3 lots/s per side) the takers keep the
// first sqrt(2 * 0.3 / (refresh_rate * density_slope)) ~ 4 ticks of each side depleted.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <vector>

#include "meridian/flow/agent.hpp"

namespace meridian::flow {

struct LatentConfig {
    double density_slope = 20.0;     // stationary latent lots per tick at distance x is density_slope * x
    double reveal_ticks = 5.0;       // posted when within this many ticks of the side's best
    double cancel_rate = 0.0;        // 1/s, extra death of posted orders
    double refresh_rate = 1.0 / 600; // 1/s, renewal (memory time 1/refresh_rate)
    double fundamental_vol_ticks_per_sqrt_s = 0.1;
    Qty unit = 5;                    // lots per latent order
    int max_ticks = 60;              // latent book extends this far from the anchor
    Ts wake_ns = 50'000'000;         // the crowd updates on this fixed clock
};

class LatentCrowd final : public Agent {
  public:
    LatentCrowd(std::uint32_t id, const LatentConfig&);  // throws std::invalid_argument on a bad config
    std::uint32_t id() const override { return id_; }
    Ts next_wakeup(Ts now, qc::RngStream&) override;
    void act(const AgentContext&, std::vector<exchange::Command>& out) override;
    void on_event(const exchange::Event&) override;
    double fundamental_vol() const override { return cfg_.fundamental_vol_ticks_per_sqrt_s; }

    [[nodiscard]] const LatentConfig& config() const noexcept { return cfg_; }
    [[nodiscard]] Px anchor() const noexcept { return anchor_; }
    [[nodiscard]] Qty latent_lots(Side) const noexcept;    // hidden intentions
    [[nodiscard]] Qty revealed_lots(Side) const noexcept;  // posted, remaining
    [[nodiscard]] std::int64_t latent_units(Side, int x) const;
    [[nodiscard]] double stationary_lots_per_side() const noexcept;

    struct Posted {
        Side side;
        int x;
        Qty leaves;
    };
    [[nodiscard]] const std::map<OrderId, Posted>& posted() const noexcept { return posted_; }

  private:
    void initialise(const AgentContext&);
    void renew(double dt, const AgentContext&, std::vector<exchange::Command>& out);
    [[nodiscard]] int first_x(const AgentContext&, int side) const;
    [[nodiscard]] Px price(Side, int x) const noexcept;

    std::uint32_t id_;
    LatentConfig cfg_;
    std::array<std::vector<std::int64_t>, 2> latent_;  // units at x (index 0 unused); [0] = buy side
    std::array<std::int64_t, 2> total_{0, 0};
    std::map<OrderId, Posted> posted_;
    Px anchor_ = 0;
    Ts last_ = 0;
    bool ready_ = false;
};

}  // namespace meridian::flow
