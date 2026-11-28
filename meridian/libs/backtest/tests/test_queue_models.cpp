// queue models [H]: scripted levels, exact numbers (hand-computed in the comments).
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/backtest/queue_model.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian;
using namespace meridian::backtest;

namespace {
qc::RngStream rng() { return core::make_stream(3, 0, core::RngPurpose::QueueModel); }
std::unique_ptr<QueueModel> make(QueueModelKind k, double power = 2.0) { return make_queue_model({k, power}); }
}  // namespace

TEST_CASE("RiskAverse: our order joins behind 100; cancel 50 does not move front; trade 30 moves it to 70") {
    auto m = make(QueueModelKind::RiskAverse);
    auto r = rng();
    std::int64_t front = 0;
    m->on_new(front, 100);
    CHECK(front == 100);
    m->on_level_decrease(front, /*back*/ 100, 50, r);
    CHECK(front == 100);
    m->on_trade_at_level(front, 30);
    CHECK(front == 70);
    m->on_trade_at_level(front, 80);  // may go negative: the excess is what reached us
    CHECK(front == -10);
}

TEST_CASE("Prob power 2: back = 0 puts the whole decrease in front (p = f(0)/(f(0)+f(front)) = 0)") {
    auto m = make(QueueModelKind::ProbPower, 2.0);
    auto r = rng();
    CHECK(m->prob_behind(100, 0) == 0.0);
    std::int64_t front = 100;
    m->on_level_decrease(front, 0, 40, r);
    CHECK(front == 60);  // front decreases by dec * (1 - p) = 40
    m->on_level_decrease(front, 0, 60, r);
    CHECK(front == 0);
    m->on_level_decrease(front, 0, 10, r);  // nothing left to reduce
    CHECK(front == 0);
}

TEST_CASE("Prob power 2: symmetric queue splits a cancel in half; skewed queues follow f(back)/(f(back)+f(front))") {
    auto m = make(QueueModelKind::ProbPower, 2.0);
    auto r = rng();
    CHECK(m->prob_behind(100, 100) == 0.5);
    std::int64_t front = 100;
    // p = 100^2 / (100^2 + 100^2) = 0.5; front' = 100 - 0.5 * 40 + min(100 - 20, 0) = 80
    m->on_level_decrease(front, 100, 40, r);
    CHECK(front == 80);
    // front 10, back 30, power 2: p = 900/(900+100) = 0.9; dec 10 -> reduction (1-p)*10 = 1; front' = 10 - 1 + min(30-9,0) = 9
    front = 10;
    CHECK(m->prob_behind(10, 30) == doctest::Approx(0.9).epsilon(1e-15));
    m->on_level_decrease(front, 30, 10, r);
    CHECK(front == 9);
    // the back cannot absorb its share: front 10, back 2, dec 20: p = 4/104; front' = 10 - (100/104)*20 + min(2 - (4/104)*20, 0) = 10 - 19.230769 + 0 < 0 -> 0
    front = 10;
    m->on_level_decrease(front, 2, 20, r);
    CHECK(front == 0);
}

TEST_CASE("Prob log: f(x) = log(1 + x)") {
    auto m = make(QueueModelKind::ProbLog);
    auto r = rng();
    // front 100, back 0: f(0) = 0 -> p = 0, the whole decrease is in front
    CHECK(m->prob_behind(100, 0) == 0.0);
    CHECK(m->prob_behind(100, 100) == 0.5);
    CHECK(m->prob_behind(3, 15) == doctest::Approx(std::log(16.0) / (std::log(16.0) + std::log(4.0))).epsilon(1e-12));
    std::int64_t front = 100;
    m->on_level_decrease(front, 0, 25, r);
    CHECK(front == 75);
}

TEST_CASE("Prob rounding is stochastic and unbiased: E[reduction] = (1 - p) * dec") {
    auto m = make(QueueModelKind::ProbPower, 2.0);
    auto r = rng();
    // front 100, back 100, dec 5: reduction = 2.5 lots; mean over many trials -> 2.5 (hard: 4 se; se = 0.5/sqrt(n))
    constexpr int n = 40'000;
    double sum = 0;
    for (int i = 0; i < n; ++i) {
        std::int64_t front = 100;
        m->on_level_decrease(front, 100, 5, r);
        CHECK((front == 98 || front == 97));
        sum += static_cast<double>(100 - front);
    }
    const double se = 0.5 / std::sqrt(static_cast<double>(n));
    CHECK(std::fabs(sum / n - 2.5) < 4.0 * se);
}

TEST_CASE("L3Fifo: exact bookkeeping of the orders ahead of us") {
    auto m = make(QueueModelKind::L3Fifo);
    auto r = rng();
    CHECK(m->exact_l3());
    std::int64_t front = 0;
    m->on_new(front, 150);
    m->on_level_decrease(front, 0, 50, r);  // an order ahead of us shrank
    CHECK(front == 100);
    m->on_trade_at_level(front, 30);
    CHECK(front == 70);
}

TEST_CASE("factory: bad power throws, other kinds are not exact") {
    CHECK_THROWS_AS(make_queue_model({QueueModelKind::ProbPower, 0.0}), std::invalid_argument);
    CHECK_THROWS_AS(make_queue_model({QueueModelKind::ProbPower, -1.0}), std::invalid_argument);
    CHECK_FALSE(make(QueueModelKind::RiskAverse)->exact_l3());
    CHECK_FALSE(make(QueueModelKind::ProbLog)->exact_l3());
}
