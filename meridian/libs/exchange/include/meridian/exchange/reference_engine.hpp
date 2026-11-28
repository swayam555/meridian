// Differential oracle: same public behaviour as Engine, written independently as a flat vector of live orders with
// O(n) scans for everything. Test use only.
#pragma once
#include <memory>

#include "meridian/exchange/engine.hpp"

namespace meridian::exchange {

class ReferenceEngine {
  public:
    explicit ReferenceEngine(const EngineConfig& = {});
    ~ReferenceEngine();
    ReferenceEngine(ReferenceEngine&&) noexcept;
    ReferenceEngine& operator=(ReferenceEngine&&) noexcept;

    void add_symbol(const SymbolSpec&);
    OrderId submit(const Command&, EventSink&);
    BookView book(SymbolId) const;
    std::optional<OrderInfo> order(OrderId) const;
    std::uint64_t state_hash() const;  // identical definition to Engine::state_hash
    Seq next_seq() const;
    std::size_t resting_orders() const;

    struct Impl;

  private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::exchange
