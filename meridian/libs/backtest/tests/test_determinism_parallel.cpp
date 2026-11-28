// sweep determinism: 16 configs at threads 1 / 4 / 16 give identical BacktestResults in index order; each run is
// a full simulated backtest with its own engine, simulator, strategy and latency model.
#include <qc/test.hpp>

#include "bt_util.hpp"

using namespace bttest;

namespace {
#ifdef MERIDIAN_TSAN
constexpr Ts kRun = 30 * kSec;
#else
constexpr Ts kRun = 100 * kSec;
#endif

bt::BacktestResult one(std::int64_t i) {
    const auto seed = static_cast<std::uint64_t>(100 + i);
    Market m(seed, kRun);
    bt::DemoMmConfig mc;
    mc.half_spread_ticks = 1 + i % 4, mc.max_inventory = 3 + i % 5;
    auto mm = bt::make_demo_mm_naive(mc, 1);
    auto lat = bt::lognormal_latency(80'000, 0.4, 40'000, 0.3, 20'000);
    bt::RunConfig cfg;
    cfg.seed = seed, cfg.start = 10 * kSec, cfg.end = kRun;
    cfg.fees.maker_micro_per_lot = -2, cfg.fees.taker_micro_per_lot = 30;
    return bt::run_sim(cfg, m.sim, m.eng, 1, *mm, *lat);
}
}  // namespace

TEST_CASE("sweep of 16 configs is bit-identical on 1, 4 and 16 threads") {
    constexpr std::int64_t n = 16;
    std::vector<bt::BacktestResult> out[3];
    const unsigned threads[3] = {1, 4, 16};
    for (int t = 0; t < 3; ++t) out[t] = bt::sweep(n, threads[t], one);
    for (int t = 0; t < 3; ++t) REQUIRE(out[t].size() == static_cast<std::size_t>(n));
    std::int64_t fills = 0;
    for (std::int64_t i = 0; i < n; ++i) {
        const auto& a = out[0][static_cast<std::size_t>(i)];
        fills += static_cast<std::int64_t>(a.fills.size());
        for (int t = 1; t < 3; ++t) {
            const auto& b = out[t][static_cast<std::size_t>(i)];
            CHECK(a.hash == b.hash);
            CHECK(a.fills.size() == b.fills.size());
            REQUIRE(a.equity.size() == b.equity.size());
            for (std::size_t k = 0; k < a.equity.size(); ++k) {
                CHECK(a.equity[k].first == b.equity[k].first);
                CHECK(std::memcmp(&a.equity[k].second, &b.equity[k].second, sizeof(double)) == 0);
            }
        }
    }
    CHECK(fills > 0);
    CHECK(out[0][0].hash != out[0][1].hash);  // the configs really differ
}

TEST_CASE("sweep: results are indexed by config, empty sweep is empty, exceptions propagate") {
    const auto r = bt::sweep(5, 4, [](std::int64_t i) {
        bt::BacktestResult b;
        b.orders_sent = i * 10;
        return b;
    });
    REQUIRE(r.size() == 5);
    for (std::int64_t i = 0; i < 5; ++i) CHECK(r[static_cast<std::size_t>(i)].orders_sent == i * 10);
    CHECK(bt::sweep(0, 4, [](std::int64_t) { return bt::BacktestResult{}; }).empty());
    CHECK_THROWS_AS(bt::sweep(4, 2, [](std::int64_t i) -> bt::BacktestResult { if (i == 2) throw std::runtime_error("x"); return {}; }),
                    std::runtime_error);
}
