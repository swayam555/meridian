// Integer accounting: cash in tick-lots, positions in lots, fees in micro tick-lots.
#pragma once
#include <cstdint>
#include <functional>
#include <map>

#include "meridian/core/types.hpp"

namespace meridian::backtest {

class Ledger {
  public:
    void on_fill(SymbolId, Side, Px, Qty, std::int64_t fee_micro);
    [[nodiscard]] Qty position(SymbolId) const;
    [[nodiscard]] Cash cash() const { return cash_; }
    [[nodiscard]] std::int64_t fees_micro() const { return fees_; }
    [[nodiscard]] std::int64_t fills() const { return fills_; }
    // cash + sum(pos * mark) - fees * 1e-6, in tick-lots.
    [[nodiscard]] double equity(const std::function<double(SymbolId)>& mark) const;
    [[nodiscard]] std::uint64_t state_hash() const;

  private:
    Cash cash_ = 0;
    std::int64_t fees_ = 0, fills_ = 0;
    std::map<SymbolId, Qty> pos_;
};

}  // namespace meridian::backtest
