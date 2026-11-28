// Fundamental value types shared by every Meridian library (ARCHITECTURE 6.1).
#pragma once
#include <cstdint>
#include <limits>

namespace meridian {
using Px = std::int64_t;   // price in ticks
using Qty = std::int64_t;  // quantity in lots
using Ts = std::int64_t;   // simulated time, nanoseconds
using Cash = std::int64_t; // tick-lots (price ticks x lots)
using SymbolId = std::uint16_t;
using OrderId = std::uint64_t;
using OwnerId = std::uint32_t;
using ClientOrderId = std::uint64_t;
using Seq = std::uint64_t;

enum class Side : std::uint8_t { Buy = 0, Sell = 1 };
constexpr Side opposite(Side s) noexcept { return s == Side::Buy ? Side::Sell : Side::Buy; }
constexpr Px kNoPx = std::numeric_limits<Px>::min();
}  // namespace meridian
