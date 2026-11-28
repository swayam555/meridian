// exchange: frozen public types (ARCHITECTURE 6.4). Everything here is frozen in WP-05, including the types that
// only WP-07 implements (Stop, StopLimit, Peg, iceberg, auctions). WP-05's Engine rejects those with Unsupported.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::exchange {

enum class OrdType : std::uint8_t { Limit, Market, Stop, StopLimit, Peg };
enum class Tif : std::uint8_t { Day, Gtc, Ioc, Fok, AtOpen, AtClose };
enum class PegRef : std::uint8_t { None, Primary, Market, Mid };  // Primary = same-side best, Market = opposite best
enum class StpMode : std::uint8_t { None, CancelNewest, CancelOldest, CancelBoth, Decrement };
enum class Phase : std::uint8_t { Closed, PreOpen, OpeningAuction, Continuous, PreClose, ClosingAuction, Halted };
enum Flags : std::uint16_t { kPostOnly = 1, kHiddenNone = 0 };  // fully hidden orders are out of scope

struct SymbolSpec {
    SymbolId id = 0;
    std::string name;
    Px tick_px4 = 0;  // price of one tick in 1e-4 currency units, for ITCH
    Px min_px = 0, max_px = 0;  // inclusive valid tick range (dense ladder if max-min < 2^20)
    Px ref_px = 0;
    Qty lot = 1;
    Qty max_order_qty = 1'000'000;
    int max_sweep_levels = 1000;
    int max_stop_cascade = 10000;
};

struct NewOrder {
    SymbolId sym = 0;
    OwnerId owner = 0;
    ClientOrderId cl_id = 0;
    Side side = Side::Buy;
    OrdType type = OrdType::Limit;
    Tif tif = Tif::Day;
    Px px = kNoPx;
    Px stop_px = kNoPx;
    Qty qty = 0;
    Qty display_qty = 0;  // display_qty > 0 && < qty => iceberg (WP-07)
    PegRef peg = PegRef::None;
    Px peg_offset = 0;
    std::uint32_t stp_group = 0;
    StpMode stp = StpMode::None;
    std::uint16_t flags = 0;
    friend bool operator==(const NewOrder&, const NewOrder&) = default;
};
struct CancelOrder {
    SymbolId sym = 0;
    OwnerId owner = 0;
    OrderId id = 0;
    friend bool operator==(const CancelOrder&, const CancelOrder&) = default;
};
struct ModifyOrder {
    SymbolId sym = 0;
    OwnerId owner = 0;
    OrderId id = 0;
    Px new_px = 0;
    Qty new_qty = 0;  // total remaining
    friend bool operator==(const ModifyOrder&, const ModifyOrder&) = default;
};
struct SetPhase {
    SymbolId sym = 0;
    Phase phase = Phase::Continuous;  // drives auctions (WP-07)
    friend bool operator==(const SetPhase&, const SetPhase&) = default;
};

// Plain struct, not a variant (cheap compile). Only the sub-struct selected by `kind` is read by the engine.
struct Command {
    enum class Kind : std::uint8_t { New, Cancel, Modify, Phase } kind = Kind::New;
    Ts ts = 0;
    NewOrder n;
    CancelOrder c;
    ModifyOrder m;
    SetPhase p;
    friend bool operator==(const Command&, const Command&) = default;
};

enum class Reject : std::uint8_t {
    None, UnknownSymbol, BadQty, BadPx, PxOutOfRange, UnknownOrder, NotOwner, PostOnlyWouldCross, FokNotFillable,
    FokStpConflict, WrongPhase, Unsupported, PoolExhausted, BadTifForType
};
enum class CancelReason : std::uint8_t { User, IocRemainder, MarketNoLiquidity, Stp, AuctionUnfilled, SweepLimit, Expired };

struct Trade {
    Seq match_seq = 0;
    SymbolId sym = 0;
    OrderId taker = 0, maker = 0;
    OwnerId taker_owner = 0, maker_owner = 0;
    Px px = 0;
    Qty qty = 0;
    Side taker_side = Side::Buy;
    bool maker_done = false, taker_done = false;
    bool auction = false;
    friend bool operator==(const Trade&, const Trade&) = default;
};

struct Event {
    enum class Kind : std::uint8_t {
        Accepted, Rejected, Trade, Cancelled, Replaced, StopTriggered, PegRepriced, IcebergRefill, Imbalance, Uncross,
        PhaseChanged
    } kind = Kind::Accepted;
    Seq seq = 0;
    Ts ts = 0;
    SymbolId sym = 0;
    OrderId id = 0;
    OwnerId owner = 0;
    ClientOrderId cl_id = 0;
    Side side = Side::Buy;
    Px px = 0;
    Qty qty = 0, leaves = 0;
    Reject reject = Reject::None;
    CancelReason cancel = CancelReason::User;
    exchange::Trade trade;
    Px ind_px = 0;
    Qty paired = 0, imbalance = 0;
    Side imb_side = Side::Buy;
    Phase phase = Phase::Continuous;
    friend bool operator==(const Event&, const Event&) = default;
};

class EventSink {
  public:
    virtual ~EventSink() = default;
    virtual void on_event(const Event&) = 0;
};
class VectorSink final : public EventSink {
  public:
    std::vector<Event> events;
    void on_event(const Event& e) override { events.push_back(e); }
};

struct Level {  // one aggregated price level of a depth snapshot
    Px px = 0;
    Qty qty = 0;
    std::int32_t orders = 0;
    friend bool operator==(const Level&, const Level&) = default;
};

struct EngineConfig {
    std::uint32_t max_orders = 1u << 22;  // resting-order pool size (each slot is 64 B, allocated up front)
};

}  // namespace meridian::exchange
