#include <qc/test.hpp>

#include <cstdint>

#include "meridian/core/spsc_ring.hpp"

using namespace meridian::core;

TEST_CASE("spsc single thread: capacity, FIFO, full/empty") {
    for (const std::size_t cap : {std::size_t{1}, std::size_t{2}, std::size_t{8}, std::size_t{1024}}) {
        SpscRing<std::uint64_t> r(cap);
        CHECK(r.capacity() == cap);
        std::uint64_t v = 0;
        CHECK_FALSE(r.try_pop(v));
        for (std::uint64_t i = 0; i < cap; ++i) CHECK(r.try_push(i));
        CHECK(r.size_approx() == cap);
        CHECK_FALSE(r.try_push(999));  // full: the whole capacity is usable, the next push fails
        for (std::uint64_t i = 0; i < cap; ++i) {
            REQUIRE(r.try_pop(v));
            CHECK(v == i);
        }
        CHECK_FALSE(r.try_pop(v));
        CHECK(r.size_approx() == 0);
    }
}

TEST_CASE("spsc wraps 1e6 times") {
    SpscRing<std::uint64_t> r(8);
    std::uint64_t next_in = 0, next_out = 0, v = 0;
    // Fill 5, drain 5, repeatedly: 8-slot ring wraps every 8 pushes; 8e6 items = 1e6 wraps.
    while (next_in < 8'000'000) {
        for (int i = 0; i < 5; ++i) REQUIRE(r.try_push(next_in++));
        for (int i = 0; i < 5; ++i) {
            REQUIRE(r.try_pop(v));
            REQUIRE(v == next_out);  // exact FIFO
            ++next_out;
        }
    }
    CHECK(next_out == next_in);
}

TEST_CASE("spsc rejects non power-of-two capacity") {
    CHECK_THROWS_AS(SpscRing<int>(3), std::invalid_argument);
    CHECK_THROWS_AS(SpscRing<int>(0), std::invalid_argument);
}
