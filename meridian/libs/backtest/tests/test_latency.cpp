#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/backtest/latency.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::backtest;

TEST_CASE("constant latency returns its three delays and reports them as floors") {
    auto m = constant_latency(50'000, 20'000, 30'000);
    auto r = core::make_stream(1, 0, core::RngPurpose::Latency);
    for (int i = 0; i < 10; ++i) {
        CHECK(m->order_entry(r) == 50'000);
        CHECK(m->market_data(r) == 20'000);
        CHECK(m->ack(r) == 30'000);
    }
    CHECK(m->min_market_data() == 20'000);
    CHECK(m->min_ack() == 30'000);
    CHECK_THROWS_AS(constant_latency(-1, 0, 0), std::invalid_argument);
}

TEST_CASE("lognormal latency: floor is a hard lower bound, same seed same draws") {
    auto m = lognormal_latency(50'000, 0.5, 20'000, 0.3, 15'000);
    auto a = core::make_stream(7, 0, core::RngPurpose::Latency);
    auto b = core::make_stream(7, 0, core::RngPurpose::Latency);
    std::vector<double> entries;
    for (int i = 0; i < 20'000; ++i) {
        const Ts e = m->order_entry(a), md = m->market_data(a), ak = m->ack(a);
        CHECK(e >= 15'000);
        CHECK(md >= 15'000);
        CHECK(ak >= 15'000);
        CHECK(m->order_entry(b) == e);
        CHECK(m->market_data(b) == md);
        CHECK(m->ack(b) == ak);
        entries.push_back(static_cast<double>(e));
    }
    CHECK(m->min_market_data() == 15'000);
    // The sample median is within 3% of the nominal median (soft: it is a property of the generator, not an oracle).
    std::sort(entries.begin(), entries.end());
    meridian::testing::soft_near("soft_lognormal_median", entries[entries.size() / 2], 50'000.0, 1'500.0);
    CHECK(entries[entries.size() / 2] > 40'000.0);  // backstop 5x wider than the soft band
    CHECK(entries[entries.size() / 2] < 60'000.0);
    CHECK_THROWS_AS(lognormal_latency(0, 0.5, 1, 0.3, 0), std::invalid_argument);
    CHECK_THROWS_AS(lognormal_latency(1, -0.5, 1, 0.3, 0), std::invalid_argument);
}
