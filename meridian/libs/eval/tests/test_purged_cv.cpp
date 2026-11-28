// Purged K-fold with embargo: exact set properties, checked by brute force.
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include <meridian/testing/prop.hpp>

#include "meridian/eval/cv.hpp"

using namespace meridian::eval;

namespace {
bool contains(const std::vector<std::int64_t>& v, std::int64_t x) { return std::binary_search(v.begin(), v.end(), x); }

struct Case {
    std::vector<Interval> labels;
    int k;
    double embargo;
};
}  // namespace

TEST_CASE("no train label overlaps a test label, and the embargo is honoured (property)") {
    meridian::testing::for_all<Case>(
        "purged_kfold", 20250904, 200, 200,
        [](qc::RngStream& rng, int size) {
            Case c;
            const int T = size + 5;
            std::int64_t start = 0;
            for (int i = 0; i < T; ++i) {
                start += rng.uniform_int(0, 2);
                c.labels.push_back({start, start + rng.uniform_int(0, 12)});
            }
            c.k = static_cast<int>(rng.uniform_int(2, 5));
            c.embargo = rng.uniform() * 0.1;
            return c;
        },
        [](const Case& c, std::string& why) {
            const auto T = static_cast<std::int64_t>(c.labels.size());
            const auto h = static_cast<std::int64_t>(std::ceil(c.embargo * static_cast<double>(T)));
            const auto splits = purged_kfold(c.labels, c.k, c.embargo);
            std::vector<int> tested(static_cast<std::size_t>(T), 0);
            for (const Split& s : splits) {
                if (s.test.empty()) return why = "empty test fold", false;
                for (const auto i : s.test) ++tested[static_cast<std::size_t>(i)];
                for (const auto i : s.train) {
                    if (contains(s.test, i)) return why = "train and test intersect", false;
                    const Interval a = c.labels[static_cast<std::size_t>(i)];
                    for (const auto j : s.test) {
                        const Interval b = c.labels[static_cast<std::size_t>(j)];
                        if (a.start <= b.end && b.start <= a.end) return why = "overlap", false;
                    }
                }
                for (std::int64_t i = s.test.back() + 1; i <= std::min(T - 1, s.test.back() + h); ++i) {
                    if (contains(s.train, i)) return why = "embargoed sample in train", false;
                }
                // maximality: a sample before the test block that overlaps nothing must be kept
                std::int64_t lo = c.labels[static_cast<std::size_t>(s.test.front())].start;
                for (std::int64_t i = 0; i < s.test.front(); ++i) {
                    if (c.labels[static_cast<std::size_t>(i)].end < lo && !contains(s.train, i)) {
                        return why = "over-purged before the block", false;
                    }
                }
            }
            for (const int n : tested) {
                if (n != 1) return why = "test folds are not a partition", false;
            }
            return true;
        },
        [](const Case& c) {
            return "T=" + std::to_string(c.labels.size()) + " k=" + std::to_string(c.k) +
                   " embargo=" + std::to_string(c.embargo);
        });
}

TEST_CASE("non-overlapping labels and no embargo give plain k-fold") {
    constexpr int T = 103, k = 5;
    std::vector<Interval> labels;
    for (std::int64_t i = 0; i < T; ++i) labels.push_back({i, i});
    const auto splits = purged_kfold(labels, k, 0.0);
    REQUIRE(splits.size() == k);
    for (int f = 0; f < k; ++f) {
        std::vector<std::int64_t> test, train;
        for (std::int64_t i = 0; i < T; ++i) {
            (i >= T * f / k && i < T * (f + 1) / k ? test : train).push_back(i);
        }
        CHECK(splits[static_cast<std::size_t>(f)].test == test);
        CHECK(splits[static_cast<std::size_t>(f)].train == train);
    }
}

TEST_CASE("purge and embargo by hand") {
    // T = 20, horizon 2 (label i covers [i, i+2]), 4 folds, embargo 0.1 -> 2 samples. Test fold 1 = {5..9},
    // range [5, 11]. Purged: 3, 4 (end >= 5) and 10, 11 (start <= 11). Embargoed: 12, 13.
    std::vector<Interval> labels;
    for (std::int64_t i = 0; i < 20; ++i) labels.push_back({i, i + 2});
    const auto s = purged_kfold(labels, 4, 0.1)[1];
    CHECK(s.test == std::vector<std::int64_t>{5, 6, 7, 8, 9});
    CHECK(s.train == std::vector<std::int64_t>{0, 1, 2, 14, 15, 16, 17, 18, 19});
    // 0.07 * 100 is 7.000000000000001 in floating point; the embargo must still be 7 samples
    std::vector<Interval> p;
    for (std::int64_t i = 0; i < 100; ++i) p.push_back({i, i});
    CHECK(purged_kfold(p, 2, 0.07)[0].train.front() == 57);
}

TEST_CASE("argument checks") {
    std::vector<Interval> ok{{0, 0}, {1, 1}, {2, 2}};
    CHECK_THROWS_AS((void)purged_kfold({}, 2, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold(ok, 1, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold(ok, 4, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold(ok, 2, -0.1), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold(ok, 2, 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold({{1, 1}, {0, 0}}, 2, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)purged_kfold({{1, 0}, {2, 2}}, 2, 0.0), std::invalid_argument);
}
