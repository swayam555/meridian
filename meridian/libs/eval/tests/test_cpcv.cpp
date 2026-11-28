// CPCV: exact combinatorics and path assembly [H].
#include <qc/test.hpp>

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include "meridian/eval/cv.hpp"

using namespace meridian::eval;

namespace {
std::vector<Interval> labels_h(int T, int h) {
    std::vector<Interval> v;
    for (std::int64_t i = 0; i < T; ++i) v.push_back({i, i + h});
    return v;
}

void check_structure(int T, int N, int k, std::size_t n_splits, std::size_t phi) {
    const Cpcv c = cpcv(labels_h(T, 3), N, k, 0.01);
    CHECK(c.n_groups == N);
    CHECK(c.k_test == k);
    REQUIRE(c.splits.size() == n_splits);
    REQUIRE(c.paths.size() == phi);
    std::vector<std::size_t> tested(static_cast<std::size_t>(T), 0);
    for (const Split& s : c.splits) {
        for (const auto i : s.test) ++tested[static_cast<std::size_t>(i)];
        for (const auto i : s.train) {
            for (const auto j : s.test) CHECK_FALSE((i <= j + 3 && j <= i + 3));
        }
    }
    for (const auto n : tested) CHECK(n == phi);
    std::set<std::pair<int, int>> used;  // (split, group)
    for (const auto& path : c.paths) {
        REQUIRE(path.size() == static_cast<std::size_t>(N));  // each group exactly once per path
        for (int g = 0; g < N; ++g) {
            const int s = path[static_cast<std::size_t>(g)];
            REQUIRE(s >= 0);
            const auto& test = c.splits[static_cast<std::size_t>(s)].test;
            for (std::int64_t i = T * g / N; i < T * (g + 1) / N; ++i) {
                CHECK(std::binary_search(test.begin(), test.end(), i));
            }
            CHECK(used.insert({s, g}).second);  // no test prediction is reused across paths
        }
    }
    CHECK(used.size() == n_splits * static_cast<std::size_t>(k));
}
}  // namespace

TEST_CASE("N = 6, k = 2: 15 splits, 5 paths") { check_structure(60, 6, 2, 15, 5); }

TEST_CASE("other shapes, including uneven groups") {
    check_structure(47, 5, 1, 5, 1);
    check_structure(47, 7, 3, 35, 15);
    check_structure(30, 4, 3, 4, 3);
}

TEST_CASE("adjacent test groups are purged and embargoed as one block") {
    // T = 24, N = 6 (groups of 4), horizon 1, embargo 2 samples. First split tests groups {0,1} = samples 0..7,
    // range [0, 8]: purge 8, embargo 9 and 10.
    const Cpcv c = cpcv(labels_h(24, 1), 6, 2, 2.0 / 24);
    CHECK(c.splits[0].test.size() == 8);
    CHECK(c.splits[0].train.front() == 11);
    CHECK(c.splits[0].train.size() == 13);
}

TEST_CASE("argument checks") {
    const auto l = labels_h(100, 0);
    CHECK_THROWS_AS((void)cpcv(l, 6, 0, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)cpcv(l, 6, 6, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)cpcv(l, 101, 2, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)cpcv(l, 40, 20, 0.0), std::invalid_argument);  // too many combinations
    CHECK_THROWS_AS((void)cpcv(l, 6, 2, 1.0), std::invalid_argument);
}
