#include <qc/test.hpp>

#include <limits>

#include "meridian/feed/mold.hpp"

using namespace meridian::feed;

namespace {
MoldHeader packet(std::uint64_t seq, std::uint16_t count) {
    MoldHeader h;
    h.seq = seq, h.count = count;
    return h;
}
}  // namespace

TEST_CASE("gap tracker: 1 (3 msgs), 4 (3 msgs), 9 -> gap 7..8") {
    MoldGapTracker t;
    CHECK(t.expected() == 1);
    CHECK_FALSE(t.on_packet(packet(1, 3)).has_value());
    CHECK_FALSE(t.on_packet(packet(4, 3)).has_value());
    CHECK(t.expected() == 7);
    const auto g = t.on_packet(packet(9, 1));
    REQUIRE(g.has_value());
    CHECK(g->from == 7);
    CHECK(g->to == 8);
    CHECK(t.expected() == 10);
}

TEST_CASE("gap tracker: duplicates, overlaps, heartbeats and end of session") {
    MoldGapTracker t(100);
    CHECK_FALSE(t.on_packet(packet(90, 5)));   // old
    CHECK_FALSE(t.on_packet(packet(98, 4)));   // overlap: 98..101
    CHECK(t.expected() == 102);
    CHECK_FALSE(t.on_packet(packet(102, kMoldHeartbeat)));
    const auto g = t.on_packet(packet(105, kMoldHeartbeat));  // a heartbeat reveals the loss too
    REQUIRE(g);
    CHECK(g->from == 102);
    CHECK(g->to == 104);
    CHECK_FALSE(t.on_packet(packet(105, kMoldEndOfSession)));
    CHECK(t.expected() == 105);
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    const auto far = t.on_packet(packet(kMax - 1, 10));  // saturates instead of wrapping
    REQUIRE(far);
    CHECK(far->from <= far->to);
    CHECK(t.expected() == kMax);
}
