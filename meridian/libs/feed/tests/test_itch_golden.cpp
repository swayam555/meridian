// Hand-assembled wire bytes. Field offsets follow the specification tables.
#include <qc/test.hpp>

#include <array>
#include <cstring>

#include "meridian/feed/itch_codec.hpp"

using namespace meridian::feed;

namespace {
template <std::size_t N, class M>
void check_golden(const M& m, const std::array<unsigned char, N>& want) {
    std::array<std::byte, kMaxMessageBytes> buf{};
    REQUIRE(encode(m, buf) == N);
    CHECK(std::memcmp(buf.data(), want.data(), N) == 0);
    CHECK(encode(m, std::span(buf.data(), N - 1)) == 0);  // too small: nothing written
}
}  // namespace

TEST_CASE("AddOrder golden bytes (36)") {
    AddOrder m;
    m.h.locate = 1, m.h.tracking = 0, m.h.ts_ns = 0x000001020304ULL;
    m.ref = 0x1122334455667788ULL, m.side = 'B', m.shares = 100, m.px4 = 1234500;
    std::memcpy(m.stock, "AAPL    ", 8);
    check_golden(m, std::array<unsigned char, 36>{
        0x41,                                            // 'A'
        0x00, 0x01,                                      // locate
        0x00, 0x00,                                      // tracking
        0x00, 0x00, 0x01, 0x02, 0x03, 0x04,              // timestamp
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,  // order reference
        0x42,                                            // 'B'
        0x00, 0x00, 0x00, 0x64,                          // shares 100
        0x41, 0x41, 0x50, 0x4c, 0x20, 0x20, 0x20, 0x20,  // "AAPL    "
        0x00, 0x12, 0xd6, 0x44});                        // 1234500
}

TEST_CASE("OrderReplace and CrossTrade golden bytes") {
    OrderReplace u;
    u.h.locate = 0x0203, u.h.tracking = 0x0405, u.h.ts_ns = 0xFFAABBCCDDEEFF11ULL;  // only 48 bits go out
    u.orig_ref = 1, u.new_ref = 2, u.shares = 3, u.px4 = 4;
    check_golden(u, std::array<unsigned char, 35>{
        0x55, 0x02, 0x03, 0x04, 0x05, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x11,
        0, 0, 0, 0, 0, 0, 0, 1,  0, 0, 0, 0, 0, 0, 0, 2,  0, 0, 0, 3,  0, 0, 0, 4});
    CrossTrade q;
    q.shares = 0x0102030405060708ULL, q.px4 = 0x0a0b0c0d, q.match = 9, q.cross_type = 'O';
    std::memcpy(q.stock, "Z       ", 8);
    check_golden(q, std::array<unsigned char, 40>{
        0x51, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        1, 2, 3, 4, 5, 6, 7, 8,  'Z', ' ', ' ', ' ', ' ', ' ', ' ', ' ',  0x0a, 0x0b, 0x0c, 0x0d,
        0, 0, 0, 0, 0, 0, 0, 9,  'O'});
}
