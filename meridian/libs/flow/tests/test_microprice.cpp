// Queue imbalance and microprice: an exactly solvable chain, convergence and symmetry on a symmetric ZI market.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/flow/microprice.hpp"
#include "sim_util.hpp"

using namespace flowtest;
using meridian::exchange::Engine;
using qc::test::close;

TEST_CASE("queue imbalance") {
    CHECK(queue_imbalance(3, 1) == 0.5);
    CHECK(queue_imbalance(0, 4) == -1.0);
    CHECK(queue_imbalance(0, 0) == 0.0);
}

TEST_CASE("exact chain: i.i.d. imbalance, mid moves by the sign of the imbalance") {
    // Two states, next state uniform; from the high state the mid rises 1 tick w.p. 1/2, from the low one it falls.
    // Counts are built as one long cycle containing every (state, move, next state) combination exactly once.
    std::vector<double> imb, dm;
    std::vector<int> spread;
    const int seq[9] = {1, 1, 1, 0, 0, 0, 1, 0, 1};  // contains each ordered pair of states twice
    const double mv[8] = {1, 0, 1, 0, -1, -1, 0, 0};
    for (int t = 0; t < 9; ++t) {
        imb.push_back(seq[t] ? 0.5 : -0.5), spread.push_back(1), dm.push_back(t < 8 ? mv[t] : 0.0);
    }
    const MicropriceModel m = microprice_fit(imb, spread, dm, 2, 1, 50, true);
    CHECK(close(m.g1[0], -m.g1[1], 1e-12));
    CHECK(close(m.g_star[0], -m.g_star[1], 1e-12));
    CHECK(m.g1[1] > 0.0);
    CHECK(m.last_increment < 1e-6);
    CHECK(close(microprice(m, 100.0, 0.0, 1), 100.0, 1e-12));
    CHECK(close(microprice(m, 100.0, 1.0, 5), 100.0 + m.g_star[1], 1e-12));  // spread clamped
}

// Raw (unsymmetrised) data use 11 imbalance buckets: with an even count, imbalance exactly 0 (1 lot vs 1 lot, very
// common) sits on a bucket edge and always falls on the up side, which biases g near 0 (seen: g(0) = -0.07..-0.11).
TEST_CASE("symmetric ZI market: convergence, g(0) ~ 0, antisymmetry (raw, unsymmetrised data too)") {
    Engine eng(small_engine());
    MarketSim sim(sim_config(61, 14'400 * kSec), eng);
    sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
    QuoteRecorder rec(1, eng);
    sim.add_sink(&rec);
    sim.run_until(14'400 * kSec);
    MESSAGE("observations " << rec.imbalance.size());
    REQUIRE(rec.imbalance.size() > 40000);
    for (bool symmetrise : {false, true}) {
        const MicropriceModel m = microprice_fit(rec.imbalance, rec.spread, rec.next_mid_change, symmetrise ? 10 : 11, 2, symmetrise ? 40 : 6, symmetrise);
        const double g0 = microprice(m, 0.0, 0.0, 1);
        double worst = 0.0;
        for (double x : {0.1, 0.3, 0.5, 0.7})  // the |imbalance| > 0.8 buckets hold < 100 samples: noise
            worst = std::max(worst, std::fabs(microprice(m, 0.0, x, 1) + microprice(m, 0.0, -x, 1)));
        MESSAGE("symmetrise " << symmetrise << ": g(0) " << g0 << " worst asymmetry " << worst << " g(+0.9) "
                              << microprice(m, 0.0, 0.9, 1) << " last increment " << m.last_increment);
        CHECK(std::fabs(g0) < 0.05);
        CHECK(worst < 0.05);
        CHECK(microprice(m, 0.0, 0.9, 1) > 0.05);  // a heavy bid predicts an up move
        CHECK(m.last_increment < 0.01);
    }
}

TEST_CASE("bad input") {
    CHECK_THROWS_AS(microprice_fit({0.0}, {1}, {0.0}), std::invalid_argument);
    CHECK_THROWS_AS(microprice_fit({0.0, 0.0}, {1}, {0.0, 0.0}), std::invalid_argument);
    CHECK_THROWS_AS(microprice_fit({0.0, 0.0}, {1, 1}, {0.0, 0.0}, 0), std::invalid_argument);
    CHECK_THROWS_AS(microprice(MicropriceModel{}, 0.0, 0.0, 1), std::invalid_argument);
}
