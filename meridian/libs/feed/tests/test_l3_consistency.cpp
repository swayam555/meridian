// L3 consistency: the rebuilt book equals the engine (depth, shares, queue position) after every command.
#include <qc/test.hpp>

#include "l3_consistency.hpp"

TEST_CASE("L3 consistency, all live orders compared every command") {
    l3test::Stats st;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const std::string w = l3test::run(seed, 5000, 1, "l3_" + std::to_string(seed) + ".itch", st);
        REQUIRE_MESSAGE(w.empty(), w);
    }
    MESSAGE("commands=" << st.commands << " messages=" << st.messages << " trades=" << st.trades
                        << " max_live=" << st.max_live << " queue_checks=" << st.queue_checks
                        << " nonzero_queue=" << st.nonzero_queue);
    CHECK(st.trades > 5000);          // the flow really matches
    CHECK(st.nonzero_queue > 10000);  // queue positions are non-trivial
    // Every order type and phase path of the engine took part.
    using K = meridian::exchange::Event::Kind;
    for (const K k : {K::StopTriggered, K::PegRepriced, K::IcebergRefill, K::Imbalance, K::Uncross, K::PhaseChanged}) {
        MESSAGE("event kind " << static_cast<int>(k) << ": " << st.kinds[static_cast<std::size_t>(k)]);
        CHECK(st.kinds[static_cast<std::size_t>(k)] > 100);
    }
    CHECK(st.auction_trades > 500);
}
