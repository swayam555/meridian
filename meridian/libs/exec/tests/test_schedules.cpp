// Largest-remainder rounding, VWAP / TWAP slices, POV child sizing.
#include <qc/test.hpp>

#include <cmath>
#include <numeric>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exec/schedules.hpp"

using namespace meridian;
using namespace meridian::exec;

TEST_CASE("largest remainder: hand cases (exact)") {
    CHECK(round_largest_remainder(std::vector<double>{1, 1, 1}, 10) == std::vector<Qty>{4, 3, 3});
    CHECK(round_largest_remainder(std::vector<double>{0.5, 0.3, 0.2}, 10) == std::vector<Qty>{5, 3, 2});
    CHECK(round_largest_remainder(std::vector<double>{0.25, 0.25, 0.5}, 3) == std::vector<Qty>{1, 1, 1});  // ideals .75 .75 1.5
    CHECK(vwap_slices(100, std::vector<double>{1, 2, 3, 4}) == std::vector<Qty>{10, 20, 30, 40});
    CHECK(vwap_slices(7, std::vector<double>{0, 1, 0}) == std::vector<Qty>{0, 7, 0});
    CHECK(twap_slices(10, 4) == std::vector<Qty>{3, 3, 2, 2});
    CHECK(twap_slices(0, 3) == std::vector<Qty>{0, 0, 0});
    CHECK_THROWS_AS((void)round_largest_remainder(std::vector<double>{0, 0}, 5), std::invalid_argument);
    CHECK_THROWS_AS((void)round_largest_remainder(std::vector<double>{1, -1}, 5), std::invalid_argument);
    CHECK_THROWS_AS((void)round_largest_remainder(std::vector<double>{1, 1}, -1), std::invalid_argument);
    CHECK_THROWS_AS((void)twap_slices(5, 0), std::invalid_argument);
}

TEST_CASE("largest remainder: sum is exactly X and each slice is within 1 of the ideal (2000 random cases)") {
    for (int c = 0; c < 2000; ++c) {
        qc::RngStream rng = core::make_stream(1705, static_cast<std::uint64_t>(c), core::RngPurpose::TestData);
        const auto n = static_cast<std::size_t>(1 + rng.uniform_int(0, 39));
        std::vector<double> w(n);
        double s = 0.0;
        for (double& v : w) v = rng.uniform() < 0.2 ? 0.0 : rng.uniform() * 100.0, s += v;
        if (s == 0.0) w[0] = 1.0, s = 1.0;
        const Qty X = rng.uniform_int(0, 100000);
        const std::vector<Qty> q = round_largest_remainder(w, X);
        CHECK(std::accumulate(q.begin(), q.end(), Qty{0}) == X);
        for (std::size_t i = 0; i < n; ++i) {
            const double ideal = w[i] / s * static_cast<double>(X);
            CHECK(std::fabs(static_cast<double>(q[i]) - ideal) < 1.0);
            CHECK(q[i] >= 0);
        }
    }
}

TEST_CASE("pov_child: sizing, caps and carry-over") {
    PovConfig c;
    c.rate = 0.2, c.min_child = 5, c.max_child = 50;
    CHECK(pov_child(c, 100, 1000) == 25);   // 0.2 / 0.8 * 100
    CHECK(pov_child(c, 12, 1000) == 0);     // 3 < min_child: keep accumulating
    CHECK(pov_child(c, 1000, 1000) == 50);  // max_child
    CHECK(pov_child(c, 100, 10) == 10);     // capped by the remainder
    CHECK(pov_child(c, 0, 3) == 3);         // a remainder below min_child goes out whole
    CHECK(pov_child(c, 100, 0) == 0);
    c.rate = 1.0;
    CHECK_THROWS_AS((void)pov_child(c, 1, 1), std::invalid_argument);
}
