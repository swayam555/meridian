#include <qc/test.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "meridian/core/hash.hpp"

using namespace meridian::core;

TEST_CASE("fnv1a64 reference vectors") {
    CHECK(StateHasher().digest() == 0xcbf29ce484222325ULL);  // exact: empty input = offset basis
    StateHasher a;
    a.str("a");
    CHECK(a.digest() == 0xaf63dc4c8601ec8cULL);  // exact: FNV reference
    StateHasher foobar;
    foobar.str("foobar");
    CHECK(foobar.digest() == 0x85944171f73967e8ULL);  // exact: FNV reference
    const std::byte one[1] = {std::byte{'a'}};
    CHECK(fnv1a64(one) == 0xaf63dc4c8601ec8cULL);
    CHECK(fnv1a64({}) == 0xcbf29ce484222325ULL);
}

TEST_CASE("hasher: str/bytes are split-invariant, integers are little-endian bytes") {
    StateHasher a, b;
    a.str("foobar");
    b.str("foo");
    b.str("bar");
    CHECK(a.digest() == b.digest());  // no length prefix by design
    StateHasher u, v;
    u.u32(0x04030201u);
    const std::byte raw[4] = {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    v.bytes(raw);
    CHECK(u.digest() == v.digest());
    StateHasher w, x;
    w.i64(-1);
    x.u64(~0ULL);
    CHECK(w.digest() == x.digest());
}

TEST_CASE("hasher f64: -0.0 differs from +0.0, NaN payloads hashed by bits") {
    StateHasher p, n;
    p.f64(0.0);
    n.f64(-0.0);
    CHECK(p.digest() != n.digest());
    std::uint64_t b1 = 0x7FF8000000000001ULL, b2 = 0x7FF8000000000002ULL;
    double q1, q2;
    std::memcpy(&q1, &b1, 8);
    std::memcpy(&q2, &b2, 8);
    REQUIRE(std::isnan(q1));
    REQUIRE(std::isnan(q2));
    StateHasher h1, h2, h3;
    h1.f64(q1);
    h2.f64(q2);
    h3.f64(q1);
    CHECK(h1.digest() != h2.digest());
    CHECK(h1.digest() == h3.digest());
    StateHasher raw;
    raw.u64(b1);
    CHECK(raw.digest() == h1.digest());
}
