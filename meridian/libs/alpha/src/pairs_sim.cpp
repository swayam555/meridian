// A cointegrated pair of simulated markets. The common component W is a random walk and the spread s an OU process,
// both drawn up front on a fixed time grid, so the latent targets target_x = mid + W and target_y = mid + beta W + s do
// not depend on who trades. An anchor market maker re-quotes both books around the targets, zero-intelligence agents
// add flow noise. Nothing here is calibrated to a market.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/alpha/ou.hpp"
#include "meridian/alpha/pairs.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/flow/agents.hpp"

namespace meridian::alpha {
namespace {
constexpr Ts kGrid = 50'000'000;  // path grid, 50 ms

struct Path {
    Px mid = 0;
    double beta = 1.0;
    std::vector<double> w, s;
    [[nodiscard]] double lerp(const std::vector<double>& v, Ts t) const {
        const double u = std::max(0.0, static_cast<double>(t)) / static_cast<double>(kGrid);
        const auto i = static_cast<std::size_t>(u);
        if (i + 1 >= v.size()) return v.back();
        const double f = u - static_cast<double>(i);
        return v[i] * (1.0 - f) + v[i + 1] * f;
    }
    [[nodiscard]] double tx(Ts t) const { return static_cast<double>(mid) + lerp(w, t); }
    [[nodiscard]] double ty(Ts t) const { return static_cast<double>(mid) + beta * lerp(w, t) + lerp(s, t); }
};

// Re-quotes one side pair around the latent target on a fixed clock: cancel old quotes, post bid / ask one tick away.
class AnchorMm final : public flow::Agent {
  public:
    AnchorMm(std::uint32_t id, std::shared_ptr<const Path> path, bool leg_y, Qty qty, Ts every)
        : id_(id), path_(std::move(path)), leg_y_(leg_y), qty_(qty), every_(every) {}
    std::uint32_t id() const override { return id_; }
    Ts next_wakeup(Ts now, qc::RngStream&) override { return now + every_; }
    void act(const flow::AgentContext& ctx, std::vector<exchange::Command>& out) override {
        for (OrderId o : mine_) out.push_back(flow::cancel_order(ctx.sym, o));
        const double t = leg_y_ ? path_->ty(ctx.now) : path_->tx(ctx.now);
        const Px c = std::clamp<Px>(std::llround(t), 3, 2 * path_->mid - 3);
        out.push_back(flow::limit_order(ctx.sym, Side::Buy, c - 1, qty_));
        out.push_back(flow::limit_order(ctx.sym, Side::Sell, c + 1, qty_));
    }
    void on_event(const exchange::Event& e) override {
        live_.on_event(e, id_);
        mine_.clear();
        for (std::size_t i = 0; i < live_.size(); ++i) mine_.push_back(live_.at(i));
    }

  private:
    std::uint32_t id_;
    std::shared_ptr<const Path> path_;
    bool leg_y_;
    Qty qty_;
    Ts every_;
    flow::detail::LiveOrders live_;
    std::vector<OrderId> mine_;
};
}  // namespace

struct PairMarket::Impl {
    PairSimConfig cfg;
    std::shared_ptr<Path> path;
    exchange::Engine eng;
    flow::MarketSim sy, sx;

    static std::shared_ptr<Path> make_path(const PairSimConfig& c) {
        if (c.horizon <= 0 || !(c.beta > 0.0) || !(c.spread_sd_ticks > 0.0) || !(c.half_life_s > 0.0) ||
            c.common_vol_ticks_per_sqrt_s < 0.0 || c.quote_qty < 1 || c.requote_ns < 1 || c.mid < 100 ||
            c.sym_y == c.sym_x)
            throw std::invalid_argument("PairMarket: bad config");
        auto p = std::make_shared<Path>();
        p->mid = c.mid, p->beta = c.beta;
        const auto n = static_cast<std::int64_t>(c.horizon / kGrid) + 2;
        const double g = static_cast<double>(kGrid) * 1e-9;
        auto rw = core::make_stream(c.seed, 90001, core::RngPurpose::Crowd);
        p->w.resize(static_cast<std::size_t>(n), 0.0);
        const double sd = c.common_vol_ticks_per_sqrt_s * std::sqrt(g);
        for (std::size_t i = 1; i < p->w.size(); ++i) p->w[i] = p->w[i - 1] + sd * rw.normal();
        auto os = core::make_stream(c.seed, 90002, core::RngPurpose::Crowd);
        const double theta = std::log(2.0) / c.half_life_s;
        p->s = ou_simulate(theta, 0.0, c.spread_sd_ticks * std::sqrt(2.0 * theta), g, n, os);
        return p;
    }
    static flow::SimConfig sim_cfg(const PairSimConfig& c, std::uint64_t seed, SymbolId id) {
        flow::SimConfig s;
        s.seed = seed, s.horizon = c.horizon, s.sym = flow::sim_symbol(id, c.mid);
        s.fundamental_vol_ticks_per_sqrt_s = 0.0;
        return s;
    }
    explicit Impl(const PairSimConfig& c)
        : cfg(c), path(make_path(c)), eng(exchange::EngineConfig{1u << 16}),
          sy(sim_cfg(c, c.seed * 2, c.sym_y), eng), sx(sim_cfg(c, c.seed * 2 + 1, c.sym_x), eng) {
        const flow::ZiConfig zi{2.0, 0.4, 0.1, 10, 1};
        for (int i = 0; i < c.zi_agents; ++i) {
            sy.add_agent(std::make_unique<flow::ZiAgent>(static_cast<std::uint32_t>(1 + i), zi));
            sx.add_agent(std::make_unique<flow::ZiAgent>(static_cast<std::uint32_t>(11 + i), zi));
        }
        sy.add_agent(std::make_unique<AnchorMm>(100, path, true, c.quote_qty, c.requote_ns));
        sx.add_agent(std::make_unique<AnchorMm>(101, path, false, c.quote_qty, c.requote_ns));
    }
};

PairMarket::PairMarket(const PairSimConfig& c) : impl_(std::make_unique<Impl>(c)) {}
PairMarket::~PairMarket() = default;
exchange::Engine& PairMarket::engine() { return impl_->eng; }
flow::MarketSim& PairMarket::sim_y() { return impl_->sy; }
flow::MarketSim& PairMarket::sim_x() { return impl_->sx; }
std::vector<flow::MarketSim*> PairMarket::sims() { return {&impl_->sy, &impl_->sx}; }
const PairSimConfig& PairMarket::config() const { return impl_->cfg; }
double PairMarket::target_y(Ts t) const { return impl_->path->ty(t); }
double PairMarket::target_x(Ts t) const { return impl_->path->tx(t); }
double PairMarket::spread(Ts t) const { return impl_->path->lerp(impl_->path->s, t); }

}  // namespace meridian::alpha
