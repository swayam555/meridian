#include <qc/test.hpp>

#include <cstdint>
#include <vector>

#include "meridian/core/arena.hpp"

using namespace meridian::core;

TEST_CASE("arena: alignment honoured for 1, 8, 64") {
    Arena a(4096);
    for (const std::size_t al : {std::size_t{1}, std::size_t{8}, std::size_t{64}}) {
        for (int i = 0; i < 100; ++i) {
            (void)a.allocate(static_cast<std::size_t>(i % 7) + 1, 1);  // misalign the cursor
            void* p = a.allocate(24, al);
            CHECK(reinterpret_cast<std::uintptr_t>(p) % al == 0);  // exact
        }
    }
}

TEST_CASE("arena: reset reuses blocks") {
    Arena a(1024);
    for (int i = 0; i < 50; ++i) (void)a.allocate(100, 8);
    const std::size_t reserved = a.bytes_reserved();
    CHECK(reserved > 1024);
    CHECK(a.bytes_used() == 5000);
    a.reset();
    CHECK(a.bytes_used() == 0);
    CHECK(a.bytes_reserved() == reserved);  // exact: blocks kept
    for (int i = 0; i < 50; ++i) (void)a.allocate(100, 8);
    CHECK(a.bytes_reserved() == reserved);  // exact: same workload fits in the same blocks
}

TEST_CASE("arena: oversize request gets its own block; make<T> constructs") {
    Arena a(256);
    auto* big = static_cast<std::byte*>(a.allocate(10000, 64));
    CHECK(reinterpret_cast<std::uintptr_t>(big) % 64 == 0);
    big[0] = std::byte{1};
    big[9999] = std::byte{2};
    struct P { int x; double y; };
    P* p = a.make<P>(P{3, 4.5});
    CHECK(p->x == 3);
    CHECK(p->y == 4.5);
    CHECK_THROWS_AS((void)a.allocate(8, 3), std::invalid_argument);
}

TEST_CASE("pool: acquire to capacity then kNull; LIFO reuse; in_use") {
    Pool<int> pool(5);
    CHECK(pool.capacity() == 5);
    std::vector<Pool<int>::Index> got;
    for (int i = 0; i < 5; ++i) {
        const auto idx = pool.acquire();
        REQUIRE(idx != Pool<int>::kNull);
        pool[idx] = i;
        got.push_back(idx);
        CHECK(pool.in_use() == static_cast<Pool<int>::Index>(i + 1));
    }
    CHECK(pool.acquire() == Pool<int>::kNull);
    CHECK(pool.acquire() == Pool<int>::kNull);
    pool.release(got[1]);
    pool.release(got[3]);
    CHECK(pool.in_use() == 3);
    CHECK(pool.acquire() == got[3]);  // LIFO: last released comes back first
    CHECK(pool.acquire() == got[1]);
    CHECK(pool.acquire() == Pool<int>::kNull);
    CHECK(pool[got[2]] == 2);
    Pool<int> empty(0);
    CHECK(empty.acquire() == Pool<int>::kNull);
}
