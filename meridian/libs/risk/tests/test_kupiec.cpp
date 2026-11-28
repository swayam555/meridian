// Kupiec POF table (research 7.2, independently computed [H]) and the Basel traffic light.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/numerics/special.hpp"
#include "meridian/risk/backtest.hpp"

using namespace meridian::risk;

TEST_CASE("Kupiec table N=250 p=0.01 [H]") {
    // The printed table (research 7.2) reads 1.177 at x = 1, but the exact value is 1.17649113..., which is 5.09e-4 away
    // and rounds to 1.176: a rounding slip in the table. x = 1 is therefore checked against a 50-digit evaluation of
    // the formula (Python decimal), the other seven against the printed 3 decimals.
    const double want[] = {5.025, 1.176491135321076, 0.108, 0.095, 0.769, 1.957, 3.555, 5.497};
    for (int x = 0; x <= 7; ++x) {
        const double lr = kupiec_lr(250, x, 0.01);
        const double tol = x == 1 ? 1e-11 : 5e-4;
        CHECK_MESSAGE(qc::test::close(lr, want[x], tol, 0.0, "kupiec"), "x = " << x << " got " << lr);
    }
    CHECK(qc::test::close(kupiec_lr(250, 8, 0.01), 7.733550724494534, 1e-11));
    CHECK(qc::test::close(kupiec_lr(250, 9, 0.01), 10.229030632597779, 1e-11));
    CHECK(qc::test::close(kupiec_lr(250, 10, 0.01), 12.955491062356042, 1e-11));
}

TEST_CASE("Kupiec accepts exactly x = 1..6 at 5% [H]") {
    const double crit = meridian::numerics::chi2_inv(0.95, 1.0);
    CHECK(qc::test::close(crit, 3.841, 1e-3));
    for (int x = 0; x <= 12; ++x) {
        const bool accept = kupiec_lr(250, x, 0.01) < crit;
        CHECK_MESSAGE(accept == (x >= 1 && x <= 6), "x = " << x);
    }
}

TEST_CASE("Kupiec equals the direct formula, x = 0 uses 0 ln 0 = 0") {
    for (const std::int64_t n : {250, 500, 1000}) {
        for (const std::int64_t x : {1, 2, 5, 12}) {
            for (const double p : {0.01, 0.05}) {
                const double N = static_cast<double>(n), X = static_cast<double>(x);
                const double direct = -2.0 * std::log(std::pow(1.0 - p, N - X) * std::pow(p, X)) +
                                      2.0 * std::log(std::pow(1.0 - X / N, N - X) * std::pow(X / N, X));
                CHECK(qc::test::close(kupiec_lr(n, x, p), direct, 1e-12, 1e-12));
            }
        }
    }
    CHECK(qc::test::close(kupiec_lr(250, 0, 0.01), -2.0 * 250.0 * std::log(0.99), 1e-12));  // exact x = 0 limit
    CHECK(qc::test::close(kupiec_lr(250, 250, 0.01), -2.0 * 250.0 * std::log(0.01), 1e-12));
    CHECK(qc::test::close(kupiec_lr(250, 3, 3.0 / 250.0), 0.0, 1e-12));  // x/n == p: LR = 0
}

TEST_CASE("Kupiec rejects bad arguments") {
    CHECK_THROWS_AS((void)kupiec_lr(0, 0, 0.01), std::invalid_argument);
    CHECK_THROWS_AS((void)kupiec_lr(10, 11, 0.01), std::invalid_argument);
    CHECK_THROWS_AS((void)kupiec_lr(10, -1, 0.01), std::invalid_argument);
    CHECK_THROWS_AS((void)kupiec_lr(10, 1, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)kupiec_lr(10, 1, 1.0), std::invalid_argument);
}

TEST_CASE("Basel zones [H]") {
    for (int x = 0; x <= 4; ++x) CHECK(basel_zone(x) == BaselZone::Green);
    for (int x = 5; x <= 9; ++x) CHECK(basel_zone(x) == BaselZone::Yellow);
    for (int x = 10; x <= 40; ++x) CHECK(basel_zone(x) == BaselZone::Red);
    CHECK_THROWS_AS((void)basel_zone(-1), std::invalid_argument);
}
