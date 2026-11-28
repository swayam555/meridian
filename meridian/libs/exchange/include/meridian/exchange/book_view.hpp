// Read-only view of one symbol's book, valid until the next submit() on the engine that produced it.
#pragma once
#include <span>

#include "meridian/exchange/types.hpp"

namespace meridian::exchange {

namespace detail {
// Implemented by the per-symbol state of Engine and ReferenceEngine.
class IBook {
  public:
    virtual ~IBook() = default;
    virtual Px best_bid() const = 0;
    virtual Px best_ask() const = 0;
    virtual Qty qty_at(Side, Px) const = 0;
    virtual int depth(Side, std::span<Level>) const = 0;
    virtual std::int64_t queue_ahead(OrderId) const = 0;
    virtual Px last_trade_px() const = 0;
    virtual Phase phase() const = 0;
};
}  // namespace detail

class BookView {
  public:
    BookView() = default;  // empty view (unknown symbol)
    explicit BookView(const detail::IBook* b) : b_(b) {}
    Px best_bid() const { return b_ ? b_->best_bid() : kNoPx; }
    Px best_ask() const { return b_ ? b_->best_ask() : kNoPx; }
    Qty bid_qty_at(Px p) const { return b_ ? b_->qty_at(Side::Buy, p) : 0; }
    Qty ask_qty_at(Px p) const { return b_ ? b_->qty_at(Side::Sell, p) : 0; }
    // Fills up to out.size() levels, best first; returns the number written.
    int depth(Side s, std::span<Level> out) const { return b_ ? b_->depth(s, out) : 0; }
    // Lots ahead of this order at its price level (L3); -1 if the order is not resting in this symbol.
    std::int64_t queue_ahead(OrderId id) const { return b_ ? b_->queue_ahead(id) : -1; }
    Px last_trade_px() const { return b_ ? b_->last_trade_px() : kNoPx; }
    Phase phase() const { return b_ ? b_->phase() : Phase::Closed; }

  private:
    const detail::IBook* b_ = nullptr;
};

}  // namespace meridian::exchange
