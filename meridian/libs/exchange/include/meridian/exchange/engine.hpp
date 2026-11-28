// Matching engine: Limit / Market / Stop / StopLimit / Peg, IOC / FOK / AtOpen / AtClose / post-only, icebergs,
// cancel, modify, all STP modes, trading phases and auctions.
// Single threaded: callers serialise. See LIMITS.md and ARCHITECTURE 6.4 for the semantics.
#pragma once
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "meridian/exchange/book_view.hpp"
#include "meridian/exchange/types.hpp"

namespace meridian::exchange {

struct InvariantReport {
    bool ok = true;
    std::string what;
};

struct OrderInfo {
    OrderId id = 0;
    OwnerId owner = 0;
    Side side = Side::Buy;
    OrdType type = OrdType::Limit;
    Px px = 0;
    Qty leaves = 0, display = 0, hidden = 0;
    bool resting = false;
    friend bool operator==(const OrderInfo&, const OrderInfo&) = default;
};

class Engine {
  public:
    explicit Engine(const EngineConfig& = {});
    ~Engine();
    Engine(Engine&&) noexcept;
    Engine& operator=(Engine&&) noexcept;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Throws std::invalid_argument on a duplicate id, min > max, lot < 1, max_stop_cascade < 1 or max - min >= 2^20.
    void add_symbol(const SymbolSpec&);
    // Returns the OrderId assigned to a New command (0 if rejected). Hot path: never throws.
    OrderId submit(const Command&, EventSink&);
    BookView book(SymbolId) const;
    using OrderInfo = exchange::OrderInfo;
    std::optional<OrderInfo> order(OrderId) const;
    void save(std::vector<std::byte>&) const;
    void load(std::span<const std::byte>);  // replaces all state; std::invalid_argument on malformed input
    std::uint64_t state_hash() const;
    Seq next_seq() const;

    struct Impl;

  private:
    std::unique_ptr<Impl> impl_;
    friend InvariantReport check_invariants(const Engine&, SymbolId);
};

}  // namespace meridian::exchange
