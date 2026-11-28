// Latent liquidity crowd: stationary density, reveal band, price following, depletion memory, and the soft
// concavity smoke (the real impact experiment is WP-17's).
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>

#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "meridian/testing/soft.hpp"
#include "sim_util.hpp"

using namespace flowtest;
using namespace meridian::exchange;

namespace {
struct Market {
    Engine eng{small_engine()};
    MarketSim sim;
    LatentCrowd* crowd = nullptr;
    Counter count;
    Market(std::uint64_t seed, Ts horizon, const LatentConfig& lc, bool noise) : sim(sim_config(seed, horizon), eng) {
        auto c = std::make_unique<LatentCrowd>(1, lc);
        crowd = c.get();
        sim.add_agent(std::move(c));
        if (noise) sim.add_agent(std::make_unique<NoiseTaker>(2, NoiseTakerConfig{}));
        sim.add_sink(&count);
    }
    Qty total_lots(Side s) const { return crowd->latent_lots(s) + crowd->revealed_lots(s); }
};
}  // namespace

TEST_CASE("stationary volume without takers: Poisson around density_slope * x (4 sd)") {
    LatentConfig lc;
    lc.refresh_rate = 0.1;
    lc.fundamental_vol_ticks_per_sqrt_s = 0.0;
    Market m(21, 400 * kSec, lc, false);
    const double want = m.crowd->stationary_lots_per_side();
    CHECK(want == lc.density_slope * lc.max_ticks * (lc.max_ticks + 1) / 2.0);
    const double sd = std::sqrt(want * static_cast<double>(lc.unit));  // lots = unit * Poisson(want / unit)
    for (Ts t : {kSec, 100 * kSec, 400 * kSec}) {
        m.sim.run_until(t);
        for (Side s : {Side::Buy, Side::Sell}) {
            const double got = static_cast<double>(m.total_lots(s));
            MESSAGE("t=" << t / kSec << " lots " << got << " vs " << want << " sd " << sd);
            CHECK(std::fabs(got - want) < 4.0 * sd);
        }
    }
    CHECK(m.count.trades == 0);  // buys sit below the anchor, sells above: the crowd never trades with itself
    CHECK(m.count.rejected == 0);
}

TEST_CASE("reveal band, bookkeeping against the engine, and a book that is not crossed") {
    const LatentConfig lc;
    Market m(22, 600 * kSec, lc, true);
    std::vector<Level> lv(200);
    for (int t = 1; t <= 12; ++t) {
        m.sim.run_until(t * 50 * kSec);
        const BookView b = m.eng.book(1);
        CHECK(check_invariants(m.eng, 1).ok);
        REQUIRE(b.best_bid() != kNoPx);
        REQUIRE(b.best_ask() != kNoPx);
        CHECK(b.best_ask() - b.best_bid() >= 1);
        for (Side s : {Side::Buy, Side::Sell}) {
            const int n = m.eng.book(1).depth(s, lv);
            Qty book = 0;
            for (int i = 0; i < n; ++i) book += lv[static_cast<std::size_t>(i)].qty;
            CHECK(book == m.crowd->revealed_lots(s));  // the crowd is the only liquidity provider
            int near = lc.max_ticks, far = 0;
            for (const auto& [id, p] : m.crowd->posted())
                if (p.side == s) near = std::min(near, p.x), far = std::max(far, p.x);
            // one extra tick of withdrawal hysteresis; partially filled orders are never withdrawn
            CHECK(far <= near + static_cast<int>(lc.reveal_ticks) + 2);
        }
    }
    CHECK(m.count.rejected == 0);
    CHECK(m.count.unsupported == 0);
    CHECK(m.count.trades > 20);
}

TEST_CASE("the latent book follows the fundamental") {
    LatentConfig lc;
    lc.fundamental_vol_ticks_per_sqrt_s = 1.0;
    Market m(23, 400 * kSec, lc, false);
    Px lo = 1 << 20, hi = 0;
    for (int t = 1; t <= 40; ++t) {
        m.sim.run_until(t * 10 * kSec);
        const Px a = m.crowd->anchor();
        lo = std::min(lo, a), hi = std::max(hi, a);
        CHECK(std::fabs(static_cast<double>(a) - m.sim.fundamental_exact()) < 2.0);  // 0.75 hysteresis + one wake
        for (const auto& [id, p] : m.crowd->posted()) {
            const auto info = m.eng.order(id);
            REQUIRE(info);
            CHECK(info->px == (p.side == Side::Buy ? a - p.x : a + p.x));
            CHECK(info->leaves == p.leaves);
        }
    }
    CHECK(hi - lo >= 3);
    CHECK(m.count.trades == 0);
}

TEST_CASE("consumed liquidity stays consumed over times short against 1/refresh_rate") {
    LatentConfig lc;
    lc.refresh_rate = 1.0 / 600;
    lc.fundamental_vol_ticks_per_sqrt_s = 0.0;
    Market m(24, 100 * kSec, lc, false);
    m.sim.run_until(10 * kSec);
    auto near_lots = [&] {  // sell intentions, hidden or posted, within 6 ticks of the anchor
        Qty q = 0;
        for (int x = 1; x <= 6; ++x) q += m.crowd->latent_units(Side::Sell, x) * lc.unit;
        for (const auto& [id, p] : m.crowd->posted())
            if (p.side == Side::Sell && p.x <= 6) q += p.leaves;
        return q;
    };
    const Qty before = near_lots();  // stationary mean slope * (1 + ... + 6) = 420
    // Buy 600 lots in 30 clips so that the reveal band can move out behind the price.
    for (int k = 0; k < 30; ++k) {
        Command c = market_order(1, Side::Buy, 20);
        c.ts = 10 * kSec + k * kSec / 5, c.n.owner = 900;
        m.sim.inject(c);
    }
    m.sim.run_until(17 * kSec);
    CHECK(m.count.traded_lots == 600);
    const Qty after = near_lots();
    m.sim.run_until(47 * kSec);
    const Qty later = near_lots();
    MESSAGE("sell volume within 6 ticks: " << before << " before, " << after << " after 600 lots, " << later
                                           << " 30 s later");
    CHECK(before > 300);
    CHECK(after < 80);    // births over 7 s: mean 420 * 7/600 ~ 5 lots
    CHECK(later < 140);   // after 37 s: mean 420 * (1 - exp(-37/600)) ~ 25 lots
}

// WP-17 experiment shape, small: burn-in, V = hourly traded volume, TWAP buy of Q = f V as market children, impact =
// mid change over the execution window, paired with a no-metaorder run of the same seed. SOFT ONLY (RISKS R2):
// nothing here was or may be tuned; a linear law gives ratio 4, a square-root law 2.
TEST_CASE("soft: latent crowd concavity smoke") {
#ifdef MERIDIAN_TSAN
    const std::int64_t seeds = 2;
    const Ts burn = 60 * kSec, window = 30 * kSec;
    const unsigned threads = 2;
#else
    const std::int64_t seeds = 48;
    const Ts burn = 1800 * kSec, window = 120 * kSec;
    const unsigned threads = 4;
#endif
    constexpr int kSlices = 60;
    const double fractions[3] = {0.0, 0.01, 0.04};
    struct Out {
        double impact[3] = {0, 0, 0};
        double volume = 0.0;
        Qty filled[3] = {0, 0, 0}, asked[3] = {0, 0, 0};
    };
    std::vector<Out> out(static_cast<std::size_t>(seeds));
    qc::parallel_blocks(seeds, threads, [&](std::int64_t i) {
        Out& o = out[static_cast<std::size_t>(i)];
        for (int f = 0; f < 3; ++f) {
            Market m(1000 + static_cast<std::uint64_t>(i), burn + window, LatentConfig{}, true);
            auto mid = [&] { return 0.5 * static_cast<double>(m.eng.book(1).best_bid() + m.eng.book(1).best_ask()); };
            m.sim.run_until(burn / 3);
            const std::int64_t v0 = m.count.traded_lots;
            m.sim.run_until(burn);
            o.volume = static_cast<double>(m.count.traded_lots - v0) * 3600e9 / static_cast<double>(burn - burn / 3);
            const double start = mid();
            const auto q = static_cast<Qty>(std::llround(fractions[f] * o.volume));
            for (int k = 0; k < kSlices; ++k) {
                const Qty child = q * (k + 1) / kSlices - q * k / kSlices;
                if (child == 0) continue;
                Command c = market_order(1, Side::Buy, child);
                c.ts = burn + window * k / kSlices, c.n.owner = 900;
                m.sim.inject(c);
            }
            struct Own final : EventSink {
                Qty lots = 0;
                void on_event(const Event& e) override {
                    if (e.kind == Event::Kind::Trade && e.trade.taker_owner == 900) lots += e.trade.qty;
                }
            } own;
            m.sim.add_sink(&own);
            m.sim.run_until(burn + window);
            o.impact[f] = mid() - start;
            o.filled[f] = own.lots, o.asked[f] = q;
        }
    });
    qc::RunningStats vol, raw[2], paired[2];
    double fill_ratio = 1.0;
    for (const Out& o : out) {
        vol.add(o.volume);
        for (int f = 1; f < 3; ++f) {
            raw[f - 1].add(o.impact[f]);
            paired[f - 1].add(o.impact[f] - o.impact[0]);
            if (o.asked[f] > 0)
                fill_ratio = std::min(fill_ratio, static_cast<double>(o.filled[f]) / static_cast<double>(o.asked[f]));
        }
    }
    const double ratio = paired[1].mean() / paired[0].mean();
    MESSAGE("hourly volume V " << vol.mean() << " lots; min fill ratio " << fill_ratio);
    MESSAGE("impact (ticks) Q/V=0.01: raw " << raw[0].mean() << " +- " << raw[0].se() << ", paired " << paired[0].mean()
                                            << " +- " << paired[0].se());
    MESSAGE("impact (ticks) Q/V=0.04: raw " << raw[1].mean() << " +- " << raw[1].se() << ", paired " << paired[1].mean()
                                            << " +- " << paired[1].se());
    MESSAGE("paired impact ratio " << ratio << " (linear 4, square root 2)");
    meridian::testing::soft_true("soft_flow_concavity_ratio_lt_2", paired[0].mean() > 0.0 && ratio < 2.0,
                                 "ratio=" + std::to_string(ratio));
    CHECK(std::isfinite(paired[1].mean()));
}
