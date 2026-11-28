// WORKPLAN WP-08 full size: 30 seeds x 50 000 engine commands.
#include <qc/test.hpp>

#include "l3_consistency.hpp"

TEST_CASE("L3 consistency: 30 seeds x 50 000 commands") {
    l3test::Stats st;
    for (std::uint64_t seed = 101; seed <= 130; ++seed) {
        const std::string w = l3test::run(seed, 50000, 64, "l3_slow_" + std::to_string(seed) + ".itch", st);
        REQUIRE_MESSAGE(w.empty(), w);
    }
    CHECK(st.commands == 30 * 50000);
    MESSAGE("messages=" << st.messages << " trades=" << st.trades << " max_live=" << st.max_live
                        << " queue_checks=" << st.queue_checks << " nonzero_queue=" << st.nonzero_queue);
}
