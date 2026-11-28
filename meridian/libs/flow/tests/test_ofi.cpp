// OFI: hand-computed contributions, bucketing, regression, and linearity on a ZI simulation.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/flow/ofi.hpp"
#include "meridian/testing/soft.hpp"
#include "sim_util.hpp"

using namespace flowtest;
using namespace meridian::exchange;
using qc::test::close;

TEST_CASE("hand case: contributions, mid changes, empty buckets") {
    Engine eng(small_engine());
    eng.add_symbol(sim_symbol(1, 100));
    OfiAccumulator acc(1, eng, 10);
    VectorSink sink;
    auto step = [&](const Command& c, Ts ts) {
        const OrderId id = eng.submit(c, sink);
        acc.on_command_end(ts);
        return id;
    };
    step(limit_order(1, Side::Buy, 99, 5), 0);
    step(limit_order(1, Side::Sell, 101, 7), 1);  // first two-sided observation: bid 99x5, ask 101x7
    step(limit_order(1, Side::Buy, 99, 3), 2);    // bid size +3                    e = +3
    step(limit_order(1, Side::Sell, 101, 2), 3);  // ask size +2                    e = -2
    const OrderId up = step(limit_order(1, Side::Buy, 100, 4), 4);  // new best bid  e = +4
    step(cancel_order(1, up), 12);                // best bid falls back: e = -4 (next bucket)
    step(limit_order(1, Side::Sell, 100, 1), 35);  // better ask: e = -1
    step(limit_order(1, Side::Sell, 110, 1), 41);  // deep order: e = 0
    const auto s = acc.samples();
    REQUIRE(s.size() == 4);
    CHECK(s[0].t0 == 0);
    CHECK(s[0].t1 == 10);
    CHECK(s[0].ofi == 3.0 - 2.0 + 4.0);
    CHECK(s[0].dmid_ticks == 0.5);  // 100 -> 100.5
    CHECK(close(s[0].depth, (0.5 * (8 + 7) + 0.5 * (8 + 9) + 0.5 * (4 + 9)) / 3.0, 1e-12));
    CHECK(s[1].ofi == -4.0);
    CHECK(s[1].dmid_ticks == -0.5);
    CHECK(s[2].ofi == 0.0);  // no event in [20, 30)
    CHECK(s[2].dmid_ticks == 0.0);
    CHECK(s[3].ofi == -1.0);
    CHECK(s[3].dmid_ticks == -0.5);
    CHECK_THROWS_AS(OfiAccumulator(1, eng, 0), std::invalid_argument);
}

TEST_CASE("regression recovers an exact line and handles degenerate input") {
    std::vector<OfiSample> s;
    for (int i = -5; i <= 5; ++i) s.push_back({0, 1, double(i), 0.25 * i + 1.0, 1.0});
    const OfiRegression r = ofi_regress(s);
    CHECK(close(r.beta, 0.25, 1e-12));
    CHECK(close(r.r2, 1.0, 1e-12));
    CHECK(r.n == 11);
    CHECK(ofi_regress({}).n == 0);
    CHECK(ofi_regress(std::vector<OfiSample>(5)).beta == 0.0);
}

TEST_CASE("ZI simulation: mid changes are linear in OFI") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(51, 3600 * kSec), eng);
    sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
    OfiAccumulator acc(1, eng, kSec);
    sim.add_sink(&acc);
    sim.run_until(3600 * kSec);
    const auto s = acc.samples();
    const OfiRegression r = ofi_regress(s);
    double depth = 0.0;
    for (const auto& v : s) depth += v.depth;
    depth /= static_cast<double>(s.size());
    const double t = r.beta / r.se;
    MESSAGE("n " << r.n << " beta " << r.beta << " se " << r.se << " t " << t << " R2 " << r.r2 << " mean depth "
                 << depth << " 1/(2 depth) " << 0.5 / depth);
    CHECK(r.n > 3500);
    CHECK(r.beta > 0.0);
    CHECK(t > 5.0);
    meridian::testing::soft_true("soft_flow_ofi_t_gt_10", t > 10.0, "t=" + std::to_string(t));
    meridian::testing::soft_true("soft_flow_ofi_r2_gt_0.3", r.r2 > 0.3, "r2=" + std::to_string(r.r2));
}
