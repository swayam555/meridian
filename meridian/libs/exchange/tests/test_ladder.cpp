// Private data structures against std containers: the hierarchical bitmap and the OrderId map.
#include <qc/test.hpp>

#include <map>
#include <set>

#include "../src/order_map.hpp"
#include "../src/price_ladder.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian;
using namespace meridian::exchange::detail;

TEST_CASE("bitmap: set/clear/next_ge/prev_le match std::set across level boundaries") {
    for (const std::uint64_t n : {1ULL, 2ULL, 63ULL, 64ULL, 65ULL, 4095ULL, 4096ULL, 4097ULL, 262145ULL, 1ULL << 20}) {
        auto rng = core::make_stream(n, 1, core::RngPurpose::TestData);
        Bitmap bm(n);
        std::set<std::uint64_t> ref;
        CHECK(bm.lowest() == -1);
        CHECK(bm.highest() == -1);
        const auto pick = [&]() -> std::uint64_t {
            const auto last = static_cast<std::int64_t>(n - 1);
            if (rng.uniform_int(0, 3) == 0) {  // word and block boundaries
                const std::int64_t edges[] = {0, 63, 64, 4095, 4096, 262143, 262144, last};
                return static_cast<std::uint64_t>(std::min(edges[rng.uniform_int(0, 7)], last));
            }
            return static_cast<std::uint64_t>(rng.uniform_int(0, last));
        };
        for (int i = 0; i < 4000; ++i) {
            const std::uint64_t x = pick();
            if (rng.uniform_int(0, 2) != 0) bm.set(x), ref.insert(x);
            else {
                const std::uint64_t y = !ref.empty() && rng.uniform_int(0, 1) ? *ref.begin() : x;
                bm.clear(y), ref.erase(y);
            }
            const std::uint64_t q = pick();
            const auto ge = ref.lower_bound(q);
            REQUIRE(bm.next_ge(q) == (ge == ref.end() ? -1 : static_cast<std::int64_t>(*ge)));
            const auto gt = ref.upper_bound(q);
            REQUIRE(bm.prev_le(q) == (gt == ref.begin() ? -1 : static_cast<std::int64_t>(*std::prev(gt))));
            REQUIRE(bm.test(q) == (ref.count(q) == 1));
            REQUIRE(bm.any() == !ref.empty());
        }
        CHECK(bm.count_bits() == ref.size());
        CHECK(bm.lowest() == (ref.empty() ? -1 : static_cast<std::int64_t>(*ref.begin())));
        CHECK(bm.highest() == (ref.empty() ? -1 : static_cast<std::int64_t>(*ref.rbegin())));
    }
}

TEST_CASE("order map: random insert/erase/find matches std::map through growth and tombstones") {
    auto rng = core::make_stream(5, 2, core::RngPurpose::TestData);
    OrderMap m(16);
    std::map<std::uint64_t, std::uint32_t> ref;
    std::uint64_t next = 1;
    for (int i = 0; i < 200000; ++i) {
        const auto k = rng.uniform_int(0, 9);
        if (k < 5) {
            const auto v = rng.next_u32() >> 1;
            m.insert(next, v), ref[next] = v, ++next;
        } else if (k < 9 && !ref.empty()) {
            auto it = ref.lower_bound(static_cast<std::uint64_t>(rng.uniform_int(1, static_cast<std::int64_t>(next))));
            if (it == ref.end()) it = ref.begin();
            REQUIRE(m.erase(it->first));
            REQUIRE(m.find(it->first) == OrderMap::kAbsent);
            ref.erase(it);
        } else {
            const auto q = static_cast<std::uint64_t>(rng.uniform_int(0, static_cast<std::int64_t>(next) + 3));
            const auto it = ref.find(q);
            REQUIRE(m.find(q) == (it == ref.end() ? OrderMap::kAbsent : it->second));
            if (it == ref.end()) REQUIRE(!m.erase(q));
        }
        REQUIRE(m.size() == ref.size());
    }
    for (const auto& [k, v] : ref) REQUIRE(m.find(k) == v);
    CHECK(m.find(0) == OrderMap::kAbsent);
    CHECK(m.find(~0ULL) == OrderMap::kAbsent);
    m.clear();
    CHECK(m.size() == 0);
    CHECK(m.find(1) == OrderMap::kAbsent);
}
