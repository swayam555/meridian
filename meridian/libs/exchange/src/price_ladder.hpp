// Private: dense price ladder with a hierarchical bitmap (64-ary, as many levels as needed, so best / next-best are
// O(levels) = at most 4 word operations for 2^20 ticks), the intrusive order record, and the level node.
#pragma once
#include <bit>
#include <cstdint>
#include <vector>

#include "meridian/core/arena.hpp"
#include "meridian/exchange/types.hpp"

namespace meridian::exchange::detail {

inline constexpr std::uint32_t kNil = core::Pool<int>::kNull;

// Where a live order currently sits.
enum class Where : std::uint8_t { Detached, Book, MktQ, Stop, Pending, Parked };
inline constexpr std::uint8_t kIceberg = 0x80;  // internal bit of Order::flags (the others are public Flags)

struct Order {  // 64 bytes; lives in core::Pool<Order>
    OrderId id = 0;
    Px px = 0;      // limit / peg price; kNoPx for market, stop-market and parked orders
    Qty leaves = 0;  // visible quantity on the book (an iceberg's reserve is in Ext); total elsewhere
    Seq queue_seq = 0;
    ClientOrderId cl_id = 0;
    OwnerId owner = 0;
    std::uint32_t stp_group = 0;
    std::uint32_t prev = kNil, next = kNil;
    SymbolId sym = 0;
    Side side = Side::Buy;
    Tif tif = Tif::Day;
    StpMode stp = StpMode::None;
    std::uint8_t flags = 0;
    OrdType type = OrdType::Limit;
    Where where = Where::Detached;
};
static_assert(sizeof(Order) == 64);

struct LevelNode {
    std::uint32_t head = kNil, tail = kNil;
    Qty qty = 0;
    std::int32_t count = 0;
};

class Bitmap {
  public:
    Bitmap() = default;
    explicit Bitmap(std::uint64_t nbits);
    void set(std::uint64_t i) noexcept {
        for (auto& lv : lv_) {
            lv[i >> 6] |= 1ULL << (i & 63);
            i >>= 6;
        }
    }
    void clear(std::uint64_t i) noexcept {
        for (auto& lv : lv_) {
            lv[i >> 6] &= ~(1ULL << (i & 63));
            if (lv[i >> 6] != 0) return;
            i >>= 6;
        }
    }
    bool test(std::uint64_t i) const noexcept { return (lv_[0][i >> 6] >> (i & 63)) & 1; }
    bool any() const noexcept { return lv_.back()[0] != 0; }
    std::int64_t lowest() const noexcept { return any() ? next_ge(0) : -1; }
    std::int64_t highest() const noexcept { return any() ? prev_le(nbits_ - 1) : -1; }
    // Smallest set index >= i (or largest <= i); -1 if none. i must be < nbits.
    std::int64_t next_ge(std::uint64_t i) const noexcept;
    std::int64_t prev_le(std::uint64_t i) const noexcept;
    std::uint64_t count_bits() const noexcept;  // popcount of level 0 (tests / invariants)

  private:
    std::uint64_t nbits_ = 0;
    std::vector<std::vector<std::uint64_t>> lv_;  // lv_[0] = leaves, last = single word
};

// One side of one symbol's book.
struct LadderSide {
    std::vector<LevelNode> lv;
    Bitmap bm;
    void init(std::uint64_t ticks) {
        lv.assign(ticks, LevelNode{});
        bm = Bitmap(ticks);
    }
};

}  // namespace meridian::exchange::detail
