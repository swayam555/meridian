// Same seed: equal state hash and event count; agent insertion order is irrelevant; independent runs are
// bit-identical on 1, 4 and 16 threads.
#include <qc/test.hpp>

#include <array>
#include <utility>

#include <qc/parallel.hpp>

#include "sim_util.hpp"

using namespace flowtest;

namespace {
#ifdef MERIDIAN_TSAN
constexpr Ts kRun = 5 * kSec;
#else
constexpr Ts kRun = 120 * kSec;
#endif

std::unique_ptr<Agent> agent(int kind) {
    switch (kind) {
        case 0: return std::make_unique<LatentCrowd>(1, LatentConfig{});
        case 1: return std::make_unique<NoiseTaker>(2, NoiseTakerConfig{3.0, 1, 5, 0.5, 2.0, 0.5});
        case 2: return std::make_unique<ZiAgent>(3, ZiConfig{});
        default: return std::make_unique<FundamentalTrader>(4, FundamentalTraderConfig{});
    }
}

std::pair<std::uint64_t, std::uint64_t> run(std::uint64_t seed, const std::array<int, 4>& order) {
    meridian::exchange::Engine eng(small_engine());
    MarketSim sim(sim_config(seed, kRun), eng);
    for (int k : order) sim.add_agent(agent(k));
    auto order_at = [&](Ts ts, meridian::Side s) {
        auto c = market_order(1, s, 7);
        c.ts = ts, c.n.owner = 9000;
        sim.inject(c);
    };
    order_at(kRun / 2, meridian::Side::Buy);
    order_at(kRun / 2, meridian::Side::Sell);
    sim.run_until(kRun);
    return {sim.state_hash(), sim.events()};
}
}  // namespace

TEST_CASE("same seed gives the same run; insertion order does not matter") {
    const auto a = run(41, {0, 1, 2, 3});
    CHECK(a.second > 100);  // about 360 events at the reduced tsan size, 8000+ at full size
    CHECK(run(41, {0, 1, 2, 3}) == a);
    CHECK(run(41, {3, 2, 1, 0}) == a);
    CHECK(run(41, {2, 0, 3, 1}) == a);
    CHECK(run(42, {0, 1, 2, 3}).first != a.first);
}

TEST_CASE("independent seeds are bit-identical on 1, 4 and 16 threads") {
    constexpr std::int64_t n = 16;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> out[3];
    const unsigned threads[3] = {1, 4, 16};
    for (int t = 0; t < 3; ++t) {
        out[t].resize(n);
        qc::parallel_blocks(n, threads[t], [&](std::int64_t i) {
            out[t][static_cast<std::size_t>(i)] = run(100 + static_cast<std::uint64_t>(i), {0, 1, 2, 3});
        });
    }
    CHECK(out[0] == out[1]);
    CHECK(out[0] == out[2]);
}
