#include <qc/test.hpp>

#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

#include "meridian/core/merge.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian::core;

namespace {
struct Ev {
    MergeKey k;
    int id;
};

// 3 sources, interleaved timestamps with ties across and within sources.
std::vector<std::vector<Ev>> make_streams() {
    const std::int64_t ts[3][8] = {{1, 1, 2, 5, 5, 7, 9, 9}, {1, 2, 2, 5, 6, 7, 8, 9}, {0, 1, 3, 5, 5, 7, 7, 10}};
    std::vector<std::vector<Ev>> s(3);
    int id = 0;
    for (std::uint32_t src = 0; src < 3; ++src)
        for (std::uint64_t q = 0; q < 8; ++q) s[src].push_back({{ts[src][q], src, q + 100 * src}, id++});
    return s;
}

std::vector<Ev> sorted_all(const std::vector<std::vector<Ev>>& s) {
    std::vector<Ev> all;
    for (const auto& v : s) all.insert(all.end(), v.begin(), v.end());
    std::sort(all.begin(), all.end(), [](const Ev& a, const Ev& b) { return a.k < b.k; });
    return all;
}
}  // namespace

TEST_CASE("merger: output sorted by (ts, source, seq), equal ts included") {
    const auto streams = make_streams();
    const auto want = sorted_all(streams);
    int v = 0;
    std::vector<int> got;
    DeterministicMerger<int> m(3);
    for (std::uint32_t s = 0; s < 3; ++s)
        for (const Ev& e : streams[s]) m.push(s, e.k, e.id);
    for (std::uint32_t s = 0; s < 3; ++s) m.seal(s);
    while (m.pop_ready(v)) got.push_back(v);
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) CHECK(got[i] == want[i].id);  // exact
}

TEST_CASE("merger: watermark blocks until every unsealed source has an item") {
    DeterministicMerger<int> m(2);
    int v = 0;
    m.push(0, {10, 0, 0}, 1);
    CHECK_FALSE(m.pop_ready(v));  // source 1 empty and unsealed
    m.push(1, {20, 1, 0}, 2);
    CHECK(m.pop_ready(v));
    CHECK(v == 1);
    CHECK_FALSE(m.pop_ready(v));  // source 0 empty now
    m.seal(0);
    CHECK(m.pop_ready(v));
    CHECK(v == 2);
    CHECK_FALSE(m.pop_ready(v));
    CHECK_THROWS_AS(m.push(0, {30, 0, 1}, 3), std::invalid_argument);   // push after seal
    CHECK_THROWS_AS(m.push(1, {20, 1, 0}, 3), std::invalid_argument);   // key not increasing
    CHECK_THROWS_AS(m.push(5, {1, 5, 0}, 3), std::invalid_argument);    // bad source
}

TEST_CASE("merger: identical output for 100 random push/pop interleavings") {
    const auto streams = make_streams();
    const auto want = sorted_all(streams);
    for (std::uint64_t trial = 0; trial < 100; ++trial) {
        auto rng = make_stream(7, trial, RngPurpose::TestData);
        DeterministicMerger<int> m(3);
        std::size_t next[3] = {0, 0, 0};
        std::vector<int> got;
        int v = 0;
        for (;;) {
            // Pick a random source that still has input; push its next item (per-source order is preserved).
            std::uint32_t avail[3];
            int na = 0;
            for (std::uint32_t s = 0; s < 3; ++s)
                if (next[s] < streams[s].size()) avail[na++] = s;
            if (na == 0) break;
            const std::uint32_t s = avail[rng.uniform_int(0, na - 1)];
            const Ev& e = streams[s][next[s]++];
            m.push(s, e.k, e.id);
            if (next[s] == streams[s].size()) m.seal(s);
            if (rng.uniform_int(0, 1)) {
                while (m.pop_ready(v)) got.push_back(v);  // pops interleaved with pushes
            }
        }
        while (m.pop_ready(v)) got.push_back(v);
        REQUIRE(got.size() == want.size());
        for (std::size_t i = 0; i < got.size(); ++i) REQUIRE(got[i] == want[i].id);  // exact
        CHECK(m.pending() == 0);
    }
}

TEST_CASE("merger: key out parameter") {
    DeterministicMerger<int> m(1);
    m.push(0, {42, 0, 7}, 9);
    m.seal(0);
    int v = 0;
    MergeKey k{};
    REQUIRE(m.pop_ready(v, k));
    CHECK(k.ts == 42);
    CHECK(k.seq == 7);
    CHECK(k.source_id == 0);
}
