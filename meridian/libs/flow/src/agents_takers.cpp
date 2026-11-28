// Noise taker (Poisson or Hawkes clock), fundamental trader and the agent factory.
#include <stdexcept>
#include <string>

#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"

namespace meridian::flow {

NoiseTaker::NoiseTaker(std::uint32_t id, const NoiseTakerConfig& c) : id_(id), cfg_(c) {
    if (!(c.rate > 0.0) || c.min_size < 1 || c.max_size < c.min_size || !(c.branching >= 0.0 && c.branching < 1.0) ||
        !(c.beta > 0.0) || !(c.buy_prob >= 0.0 && c.buy_prob <= 1.0))
        throw std::invalid_argument("NoiseTaker: bad config");
}

Ts NoiseTaker::next_wakeup(Ts now, qc::RngStream& rng) {
    const double mu = cfg_.rate * (1.0 - cfg_.branching);
    const double alpha = cfg_.branching * cfg_.beta;
    double s = excite_ * std::exp(-cfg_.beta * static_cast<double>(now - at_) * 1e-9);
    double t = 0.0;  // seconds after now
    for (;;) {       // Ogata thinning; one pass when there is no excitation
        const double bar = mu + s;
        const double w = rng.exponential() / bar;
        t += w;
        s *= std::exp(-cfg_.beta * w);
        if (s == 0.0 || rng.uniform() * bar <= mu + s) break;
    }
    const Ts next = after_seconds(now, t);
    excite_ = s + alpha;  // includes the jump of the event being scheduled
    at_ = next;
    return next;
}

void NoiseTaker::act(const AgentContext& ctx, std::vector<exchange::Command>& out) {
    const Side side = ctx.rng->uniform() < cfg_.buy_prob ? Side::Buy : Side::Sell;
    out.push_back(market_order(ctx.sym, side, ctx.rng->uniform_int(cfg_.min_size, cfg_.max_size)));
}

FundamentalTrader::FundamentalTrader(std::uint32_t id, const FundamentalTraderConfig& c) : id_(id), cfg_(c) {
    if (!(c.rate > 0.0) || c.threshold_ticks < 0 || c.size < 1)
        throw std::invalid_argument("FundamentalTrader: bad config");
}

Ts FundamentalTrader::next_wakeup(Ts now, qc::RngStream& rng) {
    return after_seconds(now, rng.exponential() / cfg_.rate);
}

void FundamentalTrader::act(const AgentContext& ctx, std::vector<exchange::Command>& out) {
    const Px ask = ctx.book->best_ask(), bid = ctx.book->best_bid();
    if (ask != kNoPx && ctx.fundamental - ask >= cfg_.threshold_ticks)
        out.push_back(limit_order(ctx.sym, Side::Buy, ctx.fundamental, cfg_.size, 0, exchange::Tif::Ioc));
    else if (bid != kNoPx && bid - ctx.fundamental >= cfg_.threshold_ticks)
        out.push_back(limit_order(ctx.sym, Side::Sell, ctx.fundamental, cfg_.size, 0, exchange::Tif::Ioc));
}

std::unique_ptr<Agent> make_agent(std::string_view kind, std::uint32_t id, const core::Config& c) {
    if (kind == "zi") {
        ZiConfig z;
        z.limit_rate = c.f64("limit_rate", z.limit_rate);
        z.market_rate = c.f64("market_rate", z.market_rate);
        z.cancel_rate = c.f64("cancel_rate", z.cancel_rate);
        z.max_depth_ticks = static_cast<int>(c.i64("max_depth_ticks", z.max_depth_ticks));
        z.size = c.i64("size", z.size);
        return std::make_unique<ZiAgent>(id, z);
    }
    if (kind == "noise") {
        NoiseTakerConfig n;
        n.rate = c.f64("rate", n.rate);
        n.min_size = c.i64("min_size", n.min_size);
        n.max_size = c.i64("max_size", n.max_size);
        n.branching = c.f64("branching", n.branching);
        n.beta = c.f64("beta", n.beta);
        n.buy_prob = c.f64("buy_prob", n.buy_prob);
        return std::make_unique<NoiseTaker>(id, n);
    }
    if (kind == "fundamental") {
        FundamentalTraderConfig f;
        f.rate = c.f64("rate", f.rate);
        f.threshold_ticks = c.i64("threshold_ticks", f.threshold_ticks);
        f.size = c.i64("size", f.size);
        return std::make_unique<FundamentalTrader>(id, f);
    }
    if (kind == "latent") {
        LatentConfig l;
        l.density_slope = c.f64("density_slope", l.density_slope);
        l.reveal_ticks = c.f64("reveal_ticks", l.reveal_ticks);
        l.cancel_rate = c.f64("cancel_rate", l.cancel_rate);
        l.refresh_rate = c.f64("refresh_rate", l.refresh_rate);
        l.fundamental_vol_ticks_per_sqrt_s =
            c.f64("fundamental_vol_ticks_per_sqrt_s", l.fundamental_vol_ticks_per_sqrt_s);
        l.unit = c.i64("unit", l.unit);
        l.max_ticks = static_cast<int>(c.i64("max_ticks", l.max_ticks));
        l.wake_ns = c.i64("wake_ns", l.wake_ns);
        return std::make_unique<LatentCrowd>(id, l);
    }
    throw std::invalid_argument("make_agent: unknown kind '" + std::string(kind) + "'");
}

}  // namespace meridian::flow
