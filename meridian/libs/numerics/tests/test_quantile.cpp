// quantile_type7 (Hyndman-Fan 7 = NumPy "linear"). Hand-computed values from the definition h = (n-1)p.
#include <qc/test.hpp>
#include <meridian/testing/prop.hpp>

#include <algorithm>
#include <limits>

#include "meridian/numerics/quantile.hpp"

using meridian::numerics::quantile_type7;

TEST_CASE("quantile_type7: exact cases [H]") {
    CHECK(quantile_type7({1, 2, 3, 4}, 0.5) == 2.5);
    CHECK(quantile_type7({4, 1, 3, 2}, 0.5) == 2.5);  // unsorted input
    CHECK(quantile_type7({4, 1, 3, 2}, 0.0) == 1.0);
    CHECK(quantile_type7({4, 1, 3, 2}, 1.0) == 4.0);
    CHECK(quantile_type7({7.0}, 0.3) == 7.0);
    CHECK(quantile_type7({1, 2, 3, 4, 5}, 0.5) == 3.0);
    CHECK(quantile_type7({1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 0.25) == 3.25);  // h = 2.25
    CHECK(quantile_type7({1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 0.5) == 5.5);
    CHECK(qc::test::close(quantile_type7({1, 2, 3, 4}, 0.1), 1.3, 1e-15));  // NumPy: 1.3
    CHECK(qc::test::close(quantile_type7({1, 2, 3, 4}, 0.9), 3.7, 1e-15));  // NumPy: 3.7
    CHECK(qc::test::close(quantile_type7({10, 20}, 0.75), 17.5, 1e-14));
    CHECK(quantile_type7({2.0, 2.0, 2.0}, 0.37) == 2.0);  // constant sample stays exactly constant
}

TEST_CASE("quantile_type7: invalid input") {
    CHECK_THROWS_AS((void)quantile_type7({}, 0.5), std::invalid_argument);
    CHECK_THROWS_AS((void)quantile_type7({1, 2}, -0.1), std::invalid_argument);
    CHECK_THROWS_AS((void)quantile_type7({1, 2}, 1.1), std::invalid_argument);
    CHECK_THROWS_AS((void)quantile_type7({1, 2}, std::numeric_limits<double>::quiet_NaN()), std::invalid_argument);
    CHECK_THROWS_AS((void)quantile_type7({1, std::numeric_limits<double>::quiet_NaN()}, 0.5), std::invalid_argument);
}

TEST_CASE("quantile_type7: monotone in p, bounded by min and max, permutation invariant") {
    const bool ok = meridian::testing::for_all<std::vector<double>>(
        "quantile_monotone", 7401, 60, 200,
        [](qc::RngStream& rng, int n) {
            std::vector<double> x(static_cast<std::size_t>(n));
            for (double& v : x) v = rng.normal() * 10.0;
            return x;
        },
        [](const std::vector<double>& x, std::string& why) {
            const double lo = *std::min_element(x.begin(), x.end()), hi = *std::max_element(x.begin(), x.end());
            double prev = lo;
            for (int k = 0; k <= 40; ++k) {
                const double q = quantile_type7(x, k / 40.0);
                if (q < prev || q < lo || q > hi) {
                    why = "monotonicity/bounds at p=" + std::to_string(k / 40.0);
                    return false;
                }
                prev = q;
            }
            std::vector<double> y(x.rbegin(), x.rend());
            if (quantile_type7(x, 0.37) != quantile_type7(y, 0.37)) {
                why = "permutation";
                return false;
            }
            return true;
        },
        [](const std::vector<double>& x) { return "n=" + std::to_string(x.size()); });
    CHECK(ok);
}
