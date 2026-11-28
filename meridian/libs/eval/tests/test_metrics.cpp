#include <qc/test.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "meridian/eval/metrics.hpp"

using namespace meridian::eval;

TEST_CASE("max drawdown [exact]") {
    CHECK(max_drawdown(std::vector<double>{1, 2, 1, 3, 0.5}) == 2.5);
    CHECK(max_drawdown(std::vector<double>{1, 2, 3, 4}) == 0.0);
    CHECK(max_drawdown(std::vector<double>{-1, -4, -2}) == 3.0);
    CHECK(max_drawdown(std::vector<double>{5}) == 0.0);
    CHECK(max_drawdown(std::vector<double>{}) == 0.0);
    const std::vector<double> bad{1, std::numeric_limits<double>::quiet_NaN()};
    CHECK_THROWS_AS((void)max_drawdown(bad), std::invalid_argument);
}

TEST_CASE("annualise_sr") {
    CHECK(annualise_sr(0.1, 4) == 0.2);
    CHECK(qc::test::close(annualise_sr(1.0 / std::sqrt(252.0), 252), 1.0, 1e-15));  // rounding only
    CHECK(annualise_sr(-0.5, 1) == -0.5);
    CHECK_THROWS_AS((void)annualise_sr(0.1, 0), std::invalid_argument);
}
