// ITCH -> L3 book. E/X/D/U carry no price, so the builder keeps an order reference map. std::map based: built for
// tests and replay, not for production feed rates.
#pragma once
#include <cstdint>
#include <list>
#include <map>
#include <span>
#include <string>
#include <unordered_map>

#include "meridian/exchange/types.hpp"
#include "meridian/feed/itch_codec.hpp"

namespace meridian::feed {

class L3BookBuilder final : public Handler {
  public:
    L3BookBuilder() = default;
    L3BookBuilder(const L3BookBuilder&) = delete;  // orders hold iterators into the level queues
    L3BookBuilder& operator=(const L3BookBuilder&) = delete;

    Px best_bid(std::uint16_t locate) const;  // px4 units, kNoPx if the side is empty
    Px best_ask(std::uint16_t locate) const;
    // Level::px is px4. Best first; returns the number written.
    int depth(std::uint16_t locate, Side, std::span<exchange::Level> out) const;
    std::int64_t queue_ahead(std::uint64_t ref) const;  // shares ahead at its level; -1 if the ref is not live
    std::uint32_t shares(std::uint64_t ref) const;      // 0 if not live
    std::size_t order_count() const { return orders_.size(); }
    bool crossed(std::uint16_t locate) const;  // best bid >= best ask (legal only during auctions)
    // Locates ascending, bids then asks, prices best outward, queue order: (ref, shares, px4).
    std::uint64_t state_hash() const;
    // E/C/X/D/U for a ref that is not live: counted, the book is unchanged.
    std::uint64_t unknown_refs() const { return unknown_; }
    // A/F/U that reuses a live ref or carries 0 shares, and E/C/X larger than the remaining size (clamped).
    std::uint64_t anomalies() const { return anomalies_; }
    // Structural self-check: "" if consistent (level sums, queue sizes, index size, no zero-share orders).
    std::string check() const;

    void on_add(const AddOrder&) override;
    void on_add_mpid(const AddOrderMpid&) override;
    void on_executed(const OrderExecuted&) override;
    void on_executed_price(const OrderExecutedPrice&) override;
    void on_cancel(const OrderCancel&) override;
    void on_delete(const OrderDelete&) override;
    void on_replace(const OrderReplace&) override;

  private:
    struct PriceLevel {
        std::uint64_t qty = 0;
        std::list<std::uint64_t> queue;  // refs, front first
    };
    struct Book {
        std::map<std::uint32_t, PriceLevel> side[2];  // [0] bids, [1] asks, by px4
    };
    struct Order {
        std::uint16_t locate;
        std::uint8_t side;
        std::uint32_t px4, shares;
        std::list<std::uint64_t>::iterator at;
    };
    void add(std::uint64_t ref, std::uint16_t locate, std::uint8_t side, std::uint32_t shares, std::uint32_t px4);
    void reduce(std::uint64_t ref, std::uint32_t shares);
    void remove(std::unordered_map<std::uint64_t, Order>::iterator it);
    const Book* book(std::uint16_t locate) const;

    std::map<std::uint16_t, Book> books_;
    std::unordered_map<std::uint64_t, Order> orders_;  // lookup only, never iterated for output
    std::uint64_t unknown_ = 0, anomalies_ = 0;
};

}  // namespace meridian::feed
