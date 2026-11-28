#include <qc/test.hpp>

#include <atomic>
#include <cstdint>
#include <thread>

#include "meridian/core/spsc_ring.hpp"

using namespace meridian::core;

// The producer pushes 0..N-1 while the consumer checks strictly consecutive values (exact).
TEST_CASE("spsc stress: strictly consecutive values across threads") {
#ifdef MERIDIAN_TSAN
    constexpr std::uint64_t kN = 2'000'000;
#else
    constexpr std::uint64_t kN = 50'000'000;
#endif
    for (const std::size_t cap : {std::size_t{2}, std::size_t{1024}, std::size_t{65536}}) {
        SpscRing<std::uint64_t> ring(cap);
        std::atomic<bool> bad{false};
        std::uint64_t consumed = 0;
        std::thread cons([&] {
            std::uint64_t v = 0, expect = 0;
            while (expect < kN) {
                if (ring.try_pop(v)) {
                    if (v != expect) {
                        bad.store(true);
                        break;
                    }
                    ++expect;
                }
            }
            consumed = expect;
        });
        std::thread prod([&] {
            for (std::uint64_t i = 0; i < kN && !bad.load(std::memory_order_relaxed); ++i)
                while (!ring.try_push(i) && !bad.load(std::memory_order_relaxed)) {}
        });
        prod.join();
        cons.join();
        CHECK_FALSE(bad.load());
        CHECK(consumed == kN);
        CHECK(ring.size_approx() == 0);
    }
}
