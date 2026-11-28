// Latent liquidity crowd: renewal of the latent book, price following, reveal and withdrawal.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/flow/latent.hpp"

namespace meridian::flow {

namespace {
// Poisson(mean) by counting unit-rate arrivals; O(mean).
std::int64_t poisson(qc::RngStream& r, double mean) {
    std::int64_t n = 0;
    for (double t = r.exponential(); t < mean; t += r.exponential()) ++n;
    return n;
}
// Binomial(n, p) by geometric skips; O(n p).
std::int64_t binomial(qc::RngStream& r, std::int64_t n, double p) {
    if (n <= 0 || p <= 0.0) return 0;
    if (p >= 1.0) return n;
    const double lq = std::log1p(-p);
    std::int64_t k = 0;
    double i = 0.0;
    for (;;) {
        i += std::floor(std::log(r.uniform()) / lq) + 1.0;
        if (i > static_cast<double>(n)) return k;
        ++k;
    }
}
constexpr int side_index(Side s) { return s == Side::Buy ? 0 : 1; }
}  // namespace

LatentCrowd::LatentCrowd(std::uint32_t id, const LatentConfig& c) : id_(id), cfg_(c) {
    if (!(c.density_slope > 0.0) || !(c.reveal_ticks >= 0.0) || !(c.cancel_rate >= 0.0) || !(c.refresh_rate >= 0.0) ||
        !(c.fundamental_vol_ticks_per_sqrt_s >= 0.0) || c.unit < 1 || c.max_ticks < 1 || c.max_ticks > 100'000 ||
        c.wake_ns < 1)
        throw std::invalid_argument("LatentCrowd: bad config");
    for (auto& v : latent_) v.assign(static_cast<std::size_t>(c.max_ticks) + 1, 0);
}

Ts LatentCrowd::next_wakeup(Ts now, qc::RngStream&) { return now + (ready_ ? cfg_.wake_ns : 1); }

Px LatentCrowd::price(Side s, int x) const noexcept { return s == Side::Buy ? anchor_ - x : anchor_ + x; }

Qty LatentCrowd::latent_lots(Side s) const noexcept { return total_[side_index(s)] * cfg_.unit; }
Qty LatentCrowd::revealed_lots(Side s) const noexcept {
    Qty q = 0;
    for (const auto& [id, p] : posted_)
        if (p.side == s) q += p.leaves;
    return q;
}
std::int64_t LatentCrowd::latent_units(Side s, int x) const {
    return latent_[side_index(s)].at(static_cast<std::size_t>(x));
}
double LatentCrowd::stationary_lots_per_side() const noexcept {
    const double n = cfg_.max_ticks;
    return cfg_.density_slope * n * (n + 1.0) / 2.0;
}

void LatentCrowd::initialise(const AgentContext& ctx) {
    anchor_ = static_cast<Px>(std::llround(ctx.fundamental_exact));
    for (int s = 0; s < 2; ++s)
        for (int x = 1; x <= cfg_.max_ticks; ++x) {
            const std::int64_t n = poisson(*ctx.rng, cfg_.density_slope * x / static_cast<double>(cfg_.unit));
            latent_[s][static_cast<std::size_t>(x)] = n;
            total_[s] += n;
        }
    ready_ = true;
}

// Exact transition of the immigration-death process over dt: survivors are Binomial, births Poisson.
void LatentCrowd::renew(double dt, const AgentContext& ctx, std::vector<exchange::Command>& out) {
    qc::RngStream& rng = *ctx.rng;
    const double die = -std::expm1(-cfg_.refresh_rate * dt);
    const double mass = cfg_.max_ticks * (cfg_.max_ticks + 1.0) / 2.0;  // sum of x
    for (int s = 0; s < 2; ++s) {
        for (std::int64_t k = binomial(rng, total_[s], die); k > 0; --k) {
            std::int64_t at = rng.uniform_int(0, total_[s] - 1);
            std::size_t x = 1;
            while (at >= latent_[s][x]) at -= latent_[s][x++];
            --latent_[s][x];
            --total_[s];
        }
        const double mean_births = cfg_.density_slope * mass / static_cast<double>(cfg_.unit) * die;
        for (std::int64_t k = poisson(rng, mean_births); k > 0; --k) {
            // P(x) = x / mass: smallest x with x (x+1) / 2 >= u * mass.
            const double u = rng.uniform() * mass;
            const int x = std::clamp(static_cast<int>(std::ceil(0.5 * (std::sqrt(1.0 + 8.0 * u) - 1.0))), 1,
                                     cfg_.max_ticks);
            ++latent_[s][static_cast<std::size_t>(x)];
            ++total_[s];
        }
    }
    const double die_posted = -std::expm1(-(cfg_.refresh_rate + cfg_.cancel_rate) * dt);
    if (die_posted <= 0.0) return;
    for (auto it = posted_.begin(); it != posted_.end();) {
        if (rng.uniform() < die_posted) {
            out.push_back(cancel_order(ctx.sym, it->first));
            it = posted_.erase(it);
        } else {
            ++it;
        }
    }
}

// Distance of the side's best price: the nearest of the market best, our own posted orders and latent volume.
int LatentCrowd::first_x(const AgentContext& ctx, int s) const {
    int best = cfg_.max_ticks;
    const Px mkt = s == 0 ? ctx.book->best_bid() : ctx.book->best_ask();
    if (mkt != kNoPx) {
        const Px d = s == 0 ? anchor_ - mkt : mkt - anchor_;
        best = static_cast<int>(std::clamp<Px>(d, 1, cfg_.max_ticks));
    }
    for (const auto& [id, p] : posted_)
        if (side_index(p.side) == s) best = std::min(best, p.x);
    for (int x = 1; x < best; ++x)
        if (latent_[s][static_cast<std::size_t>(x)] > 0) return x;
    return best;
}

void LatentCrowd::act(const AgentContext& ctx, std::vector<exchange::Command>& out) {
    const bool first = !ready_;
    if (first) initialise(ctx);
    else renew(static_cast<double>(ctx.now - last_) * 1e-9, ctx, out);
    last_ = ctx.now;

    // Follow the fundamental. All cancels go out before any new order, so the crowd never trades with itself.
    std::vector<exchange::Command> posts;
    if (std::fabs(ctx.fundamental_exact - static_cast<double>(anchor_)) >= 0.75) {
        anchor_ = static_cast<Px>(std::llround(ctx.fundamental_exact));
        for (const auto& [id, p] : posted_) {
            out.push_back(cancel_order(ctx.sym, id));
            posts.push_back(limit_order(ctx.sym, p.side, price(p.side, p.x), p.leaves,
                                        static_cast<ClientOrderId>(p.x)));
        }
        posted_.clear();
    }

    for (int s = 0; s < 2; ++s) {
        const Side side = s == 0 ? Side::Buy : Side::Sell;
        const int reach = std::min(cfg_.max_ticks, first_x(ctx, s) + static_cast<int>(cfg_.reveal_ticks));
        // Withdraw whole orders that are now well behind the best (one tick of hysteresis).
        for (auto it = posted_.begin(); it != posted_.end();) {
            const Posted& p = it->second;
            if (p.side == side && p.x > reach + 1 && p.leaves == cfg_.unit) {
                ++latent_[s][static_cast<std::size_t>(p.x)];
                ++total_[s];
                out.push_back(cancel_order(ctx.sym, it->first));
                it = posted_.erase(it);
            } else {
                ++it;
            }
        }
        for (int x = 1; x <= reach; ++x) {
            std::int64_t& n = latent_[s][static_cast<std::size_t>(x)];
            for (; n > 0; --n, --total_[s])
                posts.push_back(limit_order(ctx.sym, side, price(side, x), cfg_.unit, static_cast<ClientOrderId>(x)));
        }
    }
    out.insert(out.end(), posts.begin(), posts.end());
}

// New orders carry their distance x in cl_id.
void LatentCrowd::on_event(const exchange::Event& e) {
    using Kind = exchange::Event::Kind;
    if (e.kind == Kind::Trade) {
        auto fill = [&](OrderId id, bool done) {
            const auto it = posted_.find(id);
            if (it == posted_.end()) return;
            it->second.leaves -= e.trade.qty;
            if (done || it->second.leaves <= 0) posted_.erase(it);
        };
        if (e.trade.maker_owner == id_) fill(e.trade.maker, e.trade.maker_done);
        if (e.trade.taker_owner == id_) fill(e.trade.taker, e.trade.taker_done);
        return;
    }
    if (e.owner != id_) return;
    if (e.kind == Kind::Accepted) {
        posted_[e.id] = Posted{e.side, static_cast<int>(e.cl_id), e.qty};
    } else if (e.kind == Kind::Rejected && e.id == 0 && e.cl_id >= 1 &&
               e.cl_id <= static_cast<ClientOrderId>(cfg_.max_ticks)) {
        // A refused post (price outside the symbol's range, full pool) goes back to the latent book.
        ++latent_[side_index(e.side)][static_cast<std::size_t>(e.cl_id)];
        ++total_[side_index(e.side)];
    } else if (e.kind == Kind::Cancelled && e.leaves == 0) {
        posted_.erase(e.id);
    }
}

}  // namespace meridian::flow
