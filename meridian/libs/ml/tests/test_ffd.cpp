// Fractional differencing weights and application.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/ml/features.hpp"

using namespace meridian::ml;

TEST_CASE("d = 1 weights are (1, -1) then exact zeros") {
    const Vec w = ffd_weights_n(1.0, 6);
    CHECK(w[0] == 1.0);
    CHECK(w[1] == -1.0);
    for (int k = 2; k < 6; ++k) CHECK(w[static_cast<std::size_t>(k)] == 0.0);   // exact zeros: (d - k + 1) = 0 at k = 2
    const Vec t = ffd_weights(1.0, 1e-5);
    CHECK(t.size() == 2);
    CHECK(ffd_weights(1.0, 0.0).size() == 2);   // threshold 0: stops before the first exact zero
}

TEST_CASE("d = 0.5 weights are 1, -0.5, -0.125, -0.0625, -0.0390625") {
    const Vec w = ffd_weights_n(0.5, 5);
    const double want[5] = {1.0, -0.5, -0.125, -0.0625, -0.0390625};
    for (int k = 0; k < 5; ++k) CHECK(qc::test::close(w[static_cast<std::size_t>(k)], want[k], 1e-15));
    const Vec t = ffd_weights(0.5, 1e-5);
    CHECK(t.size() > 100);
    CHECK(std::fabs(t.back()) >= 1e-5);
    for (int k = 0; k < 5; ++k) CHECK(t[static_cast<std::size_t>(k)] == w[static_cast<std::size_t>(k)]);   // same recursion
    CHECK(ffd_weights(0.5, 1e-3).size() < t.size());
}

TEST_CASE("ffd_apply: d = 0 is the identity, d = 1 the first difference, window alignment") {
    const double x[] = {1, 4, 9, 16, 25, 36};
    const Vec id = ffd_apply(x, ffd_weights(0.0, 1e-5));
    REQUIRE(id.size() == 6);
    for (int i = 0; i < 6; ++i) CHECK(id[static_cast<std::size_t>(i)] == x[i]);
    const Vec diff = ffd_apply(x, ffd_weights(1.0, 1e-5));
    REQUIRE(diff.size() == 5);
    for (int i = 0; i < 5; ++i) CHECK(diff[static_cast<std::size_t>(i)] == x[i + 1] - x[i]);
    const Vec w3 = ffd_weights_n(0.5, 3);
    const Vec o = ffd_apply(x, w3);
    REQUIRE(o.size() == 4);
    CHECK(qc::test::close(o[0], 1.0 * 9 - 0.5 * 4 - 0.125 * 1, 1e-15));   // output 0 uses x[2], x[1], x[0]
    CHECK(ffd_apply(std::span<const double>(x, 2), w3).empty());
}

TEST_CASE("ffd validation") {
    CHECK_THROWS_AS((void)ffd_weights(-0.1, 1e-5), std::invalid_argument);
    CHECK_THROWS_AS((void)ffd_weights(2.5, 1e-5), std::invalid_argument);
    CHECK_THROWS_AS((void)ffd_weights_n(0.5, 0), std::invalid_argument);
    CHECK_THROWS_AS((void)ffd_apply(std::span<const double>{}, Vec{}), std::invalid_argument);
}
