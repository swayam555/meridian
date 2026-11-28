// MarketSim: sanity of an hour of ZI flow, injection, clock and argument checks.
#include <qc/test.hpp>

#include <stdexcept>

#include "sim_util.hpp"

using namespace flowtest;
using namespace meridian::exchange;

namespace {
struct Checker final : CommandBoundarySink {
    const Engine* eng = nullptr;
    std::int64_t commands = 0, bad_spread = 0, broken = 0;
    Ts last = 0;
    void on_event(const Event&) override {}
    void on_command_end(Ts ts) override {
        CHECK_UNARY(ts >= last);
        last = ts;
        const BookView b = eng->book(1);
        if (b.best_bid() != kNoPx && b.best_ask() != kNoPx && b.best_ask() - b.best_bid() < 1) ++bad_spread;
        if (++commands % 997 == 0 && !check_invariants(*eng, 1).ok) ++broken;
    }
};
}  // namespace

TEST_CASE("sim sanity: one simulated hour of a ZI crowd") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(31, 3600 * kSec), eng);
    for (std::uint32_t id = 1; id <= 3; ++id) sim.add_agent(std::make_unique<ZiAgent>(id, ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    Checker chk;
    chk.eng = &eng;
    Counter cnt;
    sim.add_sink(&chk);
    sim.add_sink(&cnt);
    while (sim.step()) {}
    CHECK(sim.now() <= 3600 * kSec);
    CHECK(sim.now() > 3599 * kSec);
    CHECK(chk.commands > 50'000);
    CHECK(static_cast<std::uint64_t>(chk.commands) == sim.commands());
    CHECK(chk.bad_spread == 0);
    CHECK(chk.broken == 0);
    CHECK(check_invariants(eng, 1).ok);
    CHECK(cnt.unsupported == 0);
    CHECK(cnt.rejected == 0);
    CHECK(cnt.trades > 1000);
}

TEST_CASE("inject: enters at its timestamp, keeps its owner; past timestamps enter now") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(32, 100 * kSec), eng);
    VectorSink sink;
    sim.add_sink(&sink);
    Command c = limit_order(1, Side::Buy, 9990, 3, 42);
    c.n.owner = 9000, c.ts = 5 * kSec;
    sim.inject(c);
    sim.run_until(4 * kSec);
    CHECK(sink.events.empty());
    CHECK(sim.now() == 4 * kSec);
    sim.run_until(6 * kSec);
    REQUIRE(sink.events.size() == 1);
    CHECK(sink.events[0].ts == 5 * kSec);
    CHECK(sink.events[0].owner == 9000);
    CHECK(sink.events[0].cl_id == 42);
    c.ts = 0;
    sim.inject(c);
    CHECK(sim.step());
    CHECK(sink.events.back().ts == 6 * kSec);
    c.ts = 200 * kSec;  // beyond the horizon: never processed
    sim.inject(c);
    CHECK_FALSE(sim.step());
}

TEST_CASE("fundamental: path independent of the agents, constant at zero volatility") {
    auto path = [](bool extra) {
        Engine eng(small_engine());
        SimConfig cfg = sim_config(33, 60 * kSec);
        cfg.fundamental_vol_ticks_per_sqrt_s = 2.0;
        MarketSim sim(cfg, eng);
        sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
        if (extra) sim.add_agent(std::make_unique<NoiseTaker>(2, NoiseTakerConfig{}));
        std::vector<double> p;
        for (int t = 1; t <= 60; ++t) sim.run_until(t * kSec), p.push_back(sim.fundamental_exact());
        return p;
    };
    const auto a = path(false), b = path(true);
    CHECK(a == b);
    CHECK(a.front() != a.back());
    Engine eng(small_engine());
    MarketSim flat(sim_config(33, 60 * kSec), eng);
    flat.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
    flat.run_until(60 * kSec);
    CHECK(flat.fundamental() == 10'000);
}

TEST_CASE("argument checks") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(34, kSec), eng);
    sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
    CHECK_THROWS_AS(sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{})), std::invalid_argument);
    CHECK_THROWS_AS(sim.add_agent(std::make_unique<ZiAgent>(MarketSim::kInjectedSource, ZiConfig{})),
                    std::invalid_argument);
    CHECK_THROWS_AS(sim.add_agent(nullptr), std::invalid_argument);
    CHECK_THROWS_AS(sim.add_sink(nullptr), std::invalid_argument);
    CHECK_THROWS_AS(MarketSim(sim_config(34, kSec), eng), std::invalid_argument);  // symbol already present
}
