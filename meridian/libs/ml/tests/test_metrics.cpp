// AUC (midranks), logloss, accuracy, R2.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/ml/metrics.hpp"

using namespace meridian::ml;

TEST_CASE("AUC: perfect = 1, reversed = 0, all ties = 0.5, hand-computed mixed case") {
    const std::vector<double> y = {0, 0, 0, 1, 1, 1};
    CHECK(auc(std::vector<double>{1, 2, 3, 4, 5, 6}, y) == 1.0);
    CHECK(auc(std::vector<double>{6, 5, 4, 3, 2, 1}, y) == 0.0);
    CHECK(auc(std::vector<double>{7, 7, 7, 7, 7, 7}, y) == 0.5);
    // scores (1,2,2,3), y (0,1,0,1): pairs (pos, neg): (2,1) win, (2,2) tie, (3,1) win, (3,2) win -> 3.5 / 4
    CHECK(auc(std::vector<double>{1, 2, 2, 3}, std::vector<double>{0, 1, 0, 1}) == 0.875);
    CHECK(std::isnan(auc(std::vector<double>{1, 2}, std::vector<double>{1, 1})));
}

TEST_CASE("AUC equals brute-force pair counting on random data with ties") {
    qc::RngStream rng(91, 0, 10);
    for (int rep = 0; rep < 20; ++rep) {
        const int n = 60 + rep;
        std::vector<double> s(static_cast<std::size_t>(n)), y(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            s[static_cast<std::size_t>(i)] = std::floor(4.0 * rng.normal());   // heavy ties
            y[static_cast<std::size_t>(i)] = rng.uniform() < 0.4 ? 1.0 : 0.0;
        }
        double num = 0, pairs = 0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                if (y[static_cast<std::size_t>(i)] == 1.0 && y[static_cast<std::size_t>(j)] == 0.0) {
                    pairs += 1;
                    num += s[static_cast<std::size_t>(i)] > s[static_cast<std::size_t>(j)] ? 1.0 : (s[static_cast<std::size_t>(i)] == s[static_cast<std::size_t>(j)] ? 0.5 : 0.0);
                }
        CHECK(qc::test::close(auc(s, y), num / pairs, 1e-14));   // both are sums of halves: exact up to one division
    }
}

TEST_CASE("logloss, accuracy and R2 hand cases") {
    CHECK(qc::test::close(logloss(std::vector<double>{0.9, 0.2}, std::vector<double>{1, 0}), -(std::log(0.9) + std::log(0.8)) / 2, 1e-15));
    CHECK(std::isfinite(logloss(std::vector<double>{0.0, 1.0}, std::vector<double>{1, 0})));   // clamped, not inf
    CHECK(accuracy(std::vector<double>{0.9, 0.2, 0.6, 0.4}, std::vector<double>{1, 0, 0, 0}) == 0.75);
    CHECK(accuracy(std::vector<double>{0.5}, std::vector<double>{1}, 0.5) == 1.0);
    const std::vector<double> y = {1, 2, 3, 4};
    CHECK(r2(y, y) == 1.0);
    CHECK(qc::test::close(r2(std::vector<double>{2.5, 2.5, 2.5, 2.5}, y), 0.0, 1e-15));
    CHECK_THROWS_AS((void)auc(std::vector<double>{1}, std::vector<double>{1, 0}), std::invalid_argument);
    CHECK_THROWS_AS((void)r2(std::vector<double>{}, std::vector<double>{}), std::invalid_argument);
}
