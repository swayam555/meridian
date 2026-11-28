// WP-07 rule 11 uncross price on hand-computed curves [H]: each case states D(p)/S(p) in a comment.
#include <qc/test.hpp>

#include <limits>
#include <vector>

#include "meridian/exchange/auction.hpp"

using namespace meridian;
using namespace meridian::exchange;

namespace {
void expect(std::vector<AuctionLevel> lv, Qty mb, Qty ms, Px ref, Px px, Qty paired, Qty imb, Side side = Side::Buy) {
    const UncrossResult u = uncross_price(lv, mb, ms, ref);
    CHECK(u.px == px);
    CHECK(u.paired == paired);
    CHECK(u.imbalance == imb);
    if (imb != 0) CHECK(u.imb_side == side);
}
void none(std::vector<AuctionLevel> lv, Qty mb, Qty ms) { expect(std::move(lv), mb, ms, 100, kNoPx, 0, 0); }
}  // namespace

TEST_CASE("degenerate curves") {
    expect({{100, 10, 10}}, 0, 0, 1, 100, 10, 0);          // 1: one price
    none({{99, 10, 0}, {101, 0, 10}}, 0, 0);               // 2: not crossed, V=0 everywhere
    none({}, 0, 0);                                        // 3: empty
    none({}, 10, 10);                                      // 4: market orders only: no candidate price
    none({{100, 5, 0}}, 5, 0);                             // 5: buy interest only
    none({{100, 0, 5}}, 0, 5);                             // 6: sell interest only
}

TEST_CASE("maximum volume decides") {
    // D: 20, 20   S: 5, 15 -> V 5, 15
    expect({{100, 0, 5}, {101, 20, 10}}, 0, 0, 100, 101, 15, 5, Side::Buy);  // 7
}

TEST_CASE("then minimum imbalance") {
    // D(99)=15 D(100)=15 D(101)=10; S(99)=5 S(100)=10 S(101)=10: V 5,10,10; |D-S| 10,5,0
    expect({{99, 0, 5}, {100, 5, 5}, {101, 10, 0}}, 0, 0, 99, 101, 10, 0);  // 8
    // D = 12, 12, 10; S = 10: V 10; |D-S| = 2, 2, 0 -> 102 although ref is 100
    expect({{100, 0, 10}, {101, 2, 0}, {102, 10, 0}}, 0, 0, 100, 102, 10, 0);  // 9
}

TEST_CASE("then market pressure") {
    // up: D = 20 at both, S = 5 at both -> highest
    expect({{100, 0, 5}, {102, 20, 0}}, 0, 0, 100, 102, 5, 15, Side::Buy);  // 10
    // down: D = 5, S = 20 -> lowest
    expect({{100, 0, 20}, {102, 5, 0}}, 0, 0, 102, 100, 5, 15, Side::Sell);  // 11
    // D = 8 everywhere; S = 5, 15, 15 -> V 5,8,8; 100 and 101 tie with D < S -> lowest
    expect({{99, 0, 5}, {100, 0, 10}, {101, 8, 0}}, 0, 0, 101, 100, 8, 7, Side::Sell);  // 12
    // market buys: D = 51, S = 10 at both -> highest
    expect({{100, 0, 10}, {105, 1, 0}}, 50, 0, 100, 105, 10, 41, Side::Buy);  // 13
    // market sells: D(99)=10 D(101)=5; S = 20: V 10, 5 -> 99
    expect({{99, 5, 0}, {101, 5, 0}}, 0, 20, 101, 99, 10, 10, Side::Sell);  // 14
}

TEST_CASE("then closest to the reference price, then lower") {
    // D = 10, S = 10 at both: V 10, imbalance 0
    const std::vector<AuctionLevel> flat{{100, 0, 10}, {104, 10, 0}};
    expect(flat, 0, 0, 103, 104, 10, 0);  // 15
    expect(flat, 0, 0, 101, 100, 10, 0);  // 16
    expect(flat, 0, 0, 102, 100, 10, 0);  // 17: equidistant -> lower
    expect(flat, 0, 0, 5000, 104, 10, 0);
    // mixed pressure: D(100)=15 S=10 (+5), D(101)=10 S=15 (-5): V 10, |imb| 5 -> reference decides
    const std::vector<AuctionLevel> mixed{{100, 5, 10}, {101, 10, 5}};
    expect(mixed, 0, 0, 101, 101, 10, 5, Side::Sell);  // 18
    expect(mixed, 0, 0, 100, 100, 10, 5, Side::Buy);   // 19
    expect(mixed, 0, 0, 200, 101, 10, 5, Side::Sell);  // 20
}

TEST_CASE("market orders count at every candidate price") {
    // D = 10; S(100)=4 S(101)=8: V 4, 8
    expect({{100, 0, 4}, {101, 0, 4}}, 10, 0, 100, 101, 8, 2, Side::Buy);  // 21
    // D(100)=10, S(100)=3+4
    expect({{100, 0, 3}}, 10, 4, 100, 100, 7, 3, Side::Buy);  // 22
}

TEST_CASE("only prices with a resting limit order are candidates") {
    // D = 5 (<=110), S = 5 (>=100): 100 and 110 tie; 105 is closer to ref but holds nothing -> lower of the two
    expect({{100, 0, 5}, {110, 5, 0}}, 0, 0, 105, 100, 5, 0);               // 23
    expect({{100, 0, 5}, {105, 0, 0}, {110, 5, 0}}, 0, 0, 105, 100, 5, 0);  // 24: empty entry ignored
}

TEST_CASE("huge quantities saturate instead of overflowing; negative prices work") {
    const Qty big = std::numeric_limits<Qty>::max() - 1;
    const UncrossResult u = uncross_price(std::vector<AuctionLevel>{{-5, big, big}, {-4, big, big}}, big, big, -4);
    CHECK(u.px == -4);
    CHECK(u.paired == std::numeric_limits<Qty>::max());
}
