// Agents: rates, prices, event tracking, clocks and the factory.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "sim_util.hpp"

using namespace flowtest;
using namespace meridian::exchange;

namespace {
struct Recorder final : EventSink {
    VectorSink all;
    void on_event(const Event& e) override { all.on_event(e); }
};
}  // namespace

TEST_CASE("zi: limit orders never cross, tracked live orders equal the resting book") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(5, 600 * kSec), eng);
    auto zi = std::make_unique<ZiAgent>(1, ZiConfig{});
    ZiAgent* z = zi.get();
    sim.add_agent(std::move(zi));
    Counter c;
    sim.add_sink(&c);
    std::vector<Level> lv(4000);
    for (int t = 1; t <= 20; ++t) {
        sim.run_until(t * 30 * kSec);
        std::size_t resting = 0;
        for (Side s : {Side::Buy, Side::Sell}) {
            const int n = eng.book(1).depth(s, lv);
            for (int i = 0; i < n; ++i) resting += static_cast<std::size_t>(lv[static_cast<std::size_t>(i)].orders);
        }
        CHECK(resting == z->live_orders());
    }
    CHECK(c.rejected == 0);  // no cancel of a dead order, no bad price
    CHECK(c.unsupported == 0);
    CHECK(c.trades > 100);
}

TEST_CASE("zi: arrival rates match the configuration (4 sd, Poisson counts)") {
    Engine eng(small_engine());
    ZiConfig cfg;
    const double T = 2000.0;
    MarketSim sim(sim_config(6, static_cast<Ts>(T) * kSec), eng);
    sim.add_agent(std::make_unique<ZiAgent>(1, cfg));
    struct Split final : EventSink {
        std::int64_t limit = 0, market = 0;
        void on_event(const Event& e) override {
            if (e.kind == Event::Kind::Accepted) ++(e.px == kNoPx ? market : limit);
        }
    } s;
    sim.add_sink(&s);
    sim.run_until(static_cast<Ts>(T) * kSec);
    const double el = 2 * cfg.limit_rate * T, em = 2 * cfg.market_rate * T;
    MESSAGE("limit " << s.limit << " vs " << el << ", market " << s.market << " vs " << em);
    CHECK(std::fabs(static_cast<double>(s.limit) - el) < 4.0 * std::sqrt(el));
    CHECK(std::fabs(static_cast<double>(s.market) - em) < 4.0 * std::sqrt(em));
}

TEST_CASE("noise taker: Poisson and Hawkes clocks have the configured stationary rate, Hawkes clusters") {
    const double rate = 2.0;
    const int n_bins = 4000;
    const double bin = 5.0;
    double var[2] = {0, 0};
    for (int hawkes = 0; hawkes < 2; ++hawkes) {
        NoiseTakerConfig cfg;
        cfg.rate = rate, cfg.branching = hawkes ? 0.6 : 0.0, cfg.beta = 2.0;
        NoiseTaker taker(3, cfg);
        auto rng = core::make_stream(8, 3, core::RngPurpose::TestData);
        std::vector<int> counts(n_bins, 0);
        Ts t = taker.next_wakeup(0, rng);
        while (t < static_cast<Ts>(n_bins * bin) * kSec) {
            ++counts[static_cast<std::size_t>(static_cast<double>(t) * 1e-9 / bin)];
            t = taker.next_wakeup(t, rng);
        }
        double mean = 0.0;
        for (int c : counts) mean += c;
        mean /= n_bins;
        for (int c : counts) var[hawkes] += (c - mean) * (c - mean);
        var[hawkes] /= n_bins - 1;
        // sd of the mean rate: sqrt(rate / (1 - branching)^2 / T)
        const double sd = std::sqrt(rate / std::pow(1.0 - cfg.branching, 2) / (n_bins * bin));
        MESSAGE("branching " << cfg.branching << " rate " << mean / bin << " var/mean " << var[hawkes] / mean);
        CHECK(std::fabs(mean / bin - rate) < 4.0 * sd);
        if (!hawkes) CHECK(std::fabs(var[0] / mean - 1.0) < 0.15);  // Poisson: dispersion 1, se ~ sqrt(2/4000)
        else CHECK(var[1] / mean > 2.0);                            // theory -> 1/(1-0.6)^2 = 6.25 for long bins
    }
}

TEST_CASE("fundamental trader: takes only when the price is far enough from the fundamental") {
    FundamentalTraderConfig cfg;
    cfg.threshold_ticks = 3;
    FundamentalTrader f(2, cfg);
    Engine eng(small_engine());
    eng.add_symbol(sim_symbol(1, 100));
    VectorSink sink;
    eng.submit(limit_order(1, Side::Sell, 98, 5), sink);
    const BookView book = eng.book(1);
    auto rng = core::make_stream(1, 2, core::RngPurpose::TestData);
    AgentContext ctx;
    ctx.book = &book, ctx.rng = &rng, ctx.sym = 1;
    std::vector<Command> out;
    ctx.fundamental = 100;
    f.act(ctx, out);
    CHECK(out.empty());
    ctx.fundamental = 101;
    f.act(ctx, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].n.side == Side::Buy);
    CHECK(out[0].n.px == 101);
    CHECK(out[0].n.tif == Tif::Ioc);
}

TEST_CASE("factory and config validation") {
    core::Config c;
    for (const char* kind : {"zi", "noise", "fundamental", "latent"}) {
        const auto a = make_agent(kind, 7, c);
        REQUIRE(a);
        CHECK(a->id() == 7);
    }
    c.set("fundamental_vol_ticks_per_sqrt_s", "0.25");
    CHECK(make_agent("latent", 1, c)->fundamental_vol() == 0.25);
    CHECK_THROWS_AS(make_agent("whale", 1, c), std::invalid_argument);
    core::Config bad;
    bad.set("rate", "-1");
    CHECK_THROWS_AS(make_agent("noise", 1, bad), std::invalid_argument);
    CHECK_THROWS_AS(ZiAgent(1, ZiConfig{0.0, 1.0, 0.1, 10, 1}), std::invalid_argument);
}
