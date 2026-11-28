#include "meridian/backtest/ledger.hpp"

#include "meridian/core/hash.hpp"

namespace meridian::backtest {

void Ledger::on_fill(SymbolId sym, Side side, Px px, Qty qty, std::int64_t fee_micro) {
    const Cash notional = px * qty;
    if (side == Side::Buy) {
        cash_ -= notional;
        pos_[sym] += qty;
    } else {
        cash_ += notional;
        pos_[sym] -= qty;
    }
    fees_ += fee_micro;
    ++fills_;
}

Qty Ledger::position(SymbolId sym) const {
    const auto it = pos_.find(sym);
    return it == pos_.end() ? 0 : it->second;
}

double Ledger::equity(const std::function<double(SymbolId)>& mark) const {
    double e = static_cast<double>(cash_);
    for (const auto& [sym, p] : pos_)
        if (p != 0) e += static_cast<double>(p) * mark(sym);
    return e - static_cast<double>(fees_) * 1e-6;
}

std::uint64_t Ledger::state_hash() const {
    core::StateHasher h;
    h.i64(cash_);
    h.i64(fees_);
    h.i64(fills_);
    for (const auto& [sym, p] : pos_) {
        h.u32(sym);
        h.i64(p);
    }
    return h.digest();
}

}  // namespace meridian::backtest
