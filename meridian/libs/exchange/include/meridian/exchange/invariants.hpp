// Invariant checker used by tests and by debug builds of the tools. Declared in engine.hpp (friend of Engine).
#pragma once
#include "meridian/exchange/engine.hpp"

namespace meridian::exchange {
// Not crossed and no waiting market order (Continuous), qty > 0, FIFO queue_seq increasing, level sums, bitmap == non-empty levels, every
// order indexable in the id map and consistent with its level. O(orders in the symbol).
InvariantReport check_invariants(const Engine&, SymbolId);
}  // namespace meridian::exchange
