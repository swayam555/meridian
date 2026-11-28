// Triple-barrier labels and spans on a hand-written path.
#include <qc/test.hpp>

#include <stdexcept>

#include <meridian/eval/cv.hpp>

#include "meridian/ml/labels.hpp"

using namespace meridian::ml;

TEST_CASE("hand-written path: labels and spans are exact") {
    // up = down = 2%, max_hold 3. Barriers per event (hi / lo):
    //  t0 100: 102 / 98     -> 103 at j=2          -> +1, [0,2]
    //  t1 101: 103.02/98.98 -> 98 at j=4 (vertical)-> -1, [1,4]
    //  t2 103: 105.06/100.94-> 99 at j=3           -> -1, [2,3]
    //  t3  99: 100.98/97.02 -> 105 at j=6          -> +1, [3,6]
    //  t4  98: 99.96/96.04  -> 100 at j=5          -> +1, [4,5]
    //  t5 100: 102/98       -> 105 at j=6          -> +1, [5,6]
    //  t6 105: path ends, no touch                 ->  0, [6,6]
    const double px[] = {100, 101, 103, 99, 98, 100, 105};
    const TripleBarrier tb = triple_barrier(px, 0.02, 0.02, 3);
    const int lab[] = {1, -1, -1, 1, 1, 1, 0};
    const std::int64_t end[] = {2, 4, 3, 6, 5, 6, 6};
    REQUIRE(tb.label.size() == 7);
    REQUIRE(tb.span.size() == 7);
    for (int t = 0; t < 7; ++t) {
        CHECK(tb.label[static_cast<std::size_t>(t)] == lab[t]);
        CHECK(tb.span[static_cast<std::size_t>(t)].start == t);
        CHECK(tb.span[static_cast<std::size_t>(t)].end == end[t]);
    }
}

TEST_CASE("vertical barrier: no touch gives label 0 and span t + max_hold; asymmetric barriers") {
    const double flat[] = {100, 100.1, 99.9, 100.05, 100.0, 100.2, 99.95, 100.1};
    const TripleBarrier tb = triple_barrier(flat, 0.05, 0.05, 3);
    for (int t = 0; t + 3 < 8; ++t) {
        CHECK(tb.label[static_cast<std::size_t>(t)] == 0);
        CHECK(tb.span[static_cast<std::size_t>(t)].end == t + 3);
    }
    CHECK(tb.span[7].end == 7);   // truncated at the end of the path
    // down barrier tighter than up: a 1% fall triggers -1, a 1% rise does not trigger +1 (up = 5%)
    const double v[] = {100, 99, 101, 100};
    const TripleBarrier a = triple_barrier(v, 0.05, 0.01, 2);
    CHECK(a.label[0] == -1);
    CHECK(a.span[0].end == 1);
    CHECK(a.label[1] == 0);
}

TEST_CASE("spans are valid purged-CV labels") {
    const double px[] = {100, 101, 103, 99, 98, 100, 105, 104, 103, 107};
    const TripleBarrier tb = triple_barrier(px, 0.02, 0.02, 3);
    const auto splits = meridian::eval::purged_kfold(tb.span, 2, 0.0);
    CHECK(splits.size() == 2);
    for (const auto& s : splits) {
        CHECK(!s.test.empty());
        for (const auto i : s.train)
            for (const auto j : s.test)
                CHECK((tb.span[static_cast<std::size_t>(i)].end < tb.span[static_cast<std::size_t>(j)].start ||
                       tb.span[static_cast<std::size_t>(i)].start > tb.span[static_cast<std::size_t>(j)].end));
    }
}

TEST_CASE("triple_barrier validation") {
    const double bad[] = {100, -1};
    CHECK_THROWS_AS((void)triple_barrier(bad, 0.01, 0.01, 2), std::invalid_argument);
    const double ok[] = {100, 101};
    CHECK_THROWS_AS((void)triple_barrier(ok, 0.0, 0.01, 2), std::invalid_argument);
    CHECK_THROWS_AS((void)triple_barrier(ok, 0.01, 0.01, 0), std::invalid_argument);
}
