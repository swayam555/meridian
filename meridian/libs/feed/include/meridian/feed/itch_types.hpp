// ITCH 5.0-style messages. Field order and sizes follow the Nasdaq TotalView-ITCH 5.0 specification (big-endian,
// 11-byte common header: type 1, stock locate 2, tracking 2, timestamp 6). Each struct lists its body fields once, in
// wire order, in `body()`; encode, decode and the size table are all generated from that one list.
#pragma once
#include <cstddef>
#include <cstdint>

namespace meridian::feed {

enum class MsgType : char {
    SystemEvent = 'S', StockDirectory = 'R', TradingAction = 'H', RegSho = 'Y', MarketParticipant = 'L',
    MwcbDecline = 'V', MwcbStatus = 'W', IpoQuoting = 'K', Luld = 'J', OperationalHalt = 'h', DirectListing = 'O',
    AddOrder = 'A', AddOrderMpid = 'F', OrderExecuted = 'E', OrderExecutedPrice = 'C', OrderCancel = 'X',
    OrderDelete = 'D', OrderReplace = 'U', Trade = 'P', CrossTrade = 'Q', BrokenTrade = 'B', Noii = 'I', Rpii = 'N'
};

// X(struct name, wire type, Handler method)
#define MERIDIAN_ITCH_MESSAGES(X)                                                                         \
    X(SystemEvent, 'S', on_system_event) X(StockDirectory, 'R', on_stock_directory)                       \
    X(TradingAction, 'H', on_trading_action) X(RegSho, 'Y', on_reg_sho)                                   \
    X(MarketParticipant, 'L', on_market_participant) X(MwcbDecline, 'V', on_mwcb_decline)                 \
    X(MwcbStatus, 'W', on_mwcb_status) X(IpoQuoting, 'K', on_ipo_quoting) X(Luld, 'J', on_luld)           \
    X(OperationalHalt, 'h', on_operational_halt) X(DirectListing, 'O', on_direct_listing)                 \
    X(AddOrder, 'A', on_add) X(AddOrderMpid, 'F', on_add_mpid) X(OrderExecuted, 'E', on_executed)         \
    X(OrderExecutedPrice, 'C', on_executed_price) X(OrderCancel, 'X', on_cancel)                          \
    X(OrderDelete, 'D', on_delete) X(OrderReplace, 'U', on_replace) X(Trade, 'P', on_trade)               \
    X(CrossTrade, 'Q', on_cross) X(BrokenTrade, 'B', on_broken) X(Noii, 'I', on_noii) X(Rpii, 'N', on_rpii)

inline constexpr std::size_t kHeaderBytes = 11;
inline constexpr std::size_t kMaxMessageBytes = 50;

struct Header {
    char type = 0;
    std::uint16_t locate = 0, tracking = 0;
    std::uint64_t ts_ns = 0;  // 48 bits on the wire (nanoseconds since midnight)
    friend bool operator==(const Header&, const Header&) = default;
};

// Alpha fields are fixed width, left justified, space padded; they are NOT NUL terminated.
#define MERIDIAN_ITCH_STRUCT(Name, Type)                          \
    Header h{Type, 0, 0, 0};                                      \
    static constexpr char kType = Type;                           \
    friend bool operator==(const Name&, const Name&) = default;   \
    template <class Self, class V>                                \
    static void body([[maybe_unused]] Self& m, [[maybe_unused]] V&& v)

struct SystemEvent {
    char event_code = ' ';  // O S Q M E C
    MERIDIAN_ITCH_STRUCT(SystemEvent, 'S') { v(m.event_code); }
};
struct StockDirectory {
    char stock[8]{};
    char market_category = ' ', financial_status = ' ';
    std::uint32_t round_lot_size = 0;
    char round_lots_only = ' ', issue_classification = ' ', issue_subtype[2]{}, authenticity = ' ';
    char short_sale_threshold = ' ', ipo_flag = ' ', luld_tier = ' ', etp_flag = ' ';
    std::uint32_t etp_leverage = 0;
    char inverse = ' ';
    MERIDIAN_ITCH_STRUCT(StockDirectory, 'R') {
        v(m.stock), v(m.market_category), v(m.financial_status), v(m.round_lot_size), v(m.round_lots_only);
        v(m.issue_classification), v(m.issue_subtype), v(m.authenticity), v(m.short_sale_threshold), v(m.ipo_flag);
        v(m.luld_tier), v(m.etp_flag), v(m.etp_leverage), v(m.inverse);
    }
};
struct TradingAction {
    char stock[8]{};
    char trading_state = ' ', reserved = ' ', reason[4]{};
    MERIDIAN_ITCH_STRUCT(TradingAction, 'H') { v(m.stock), v(m.trading_state), v(m.reserved), v(m.reason); }
};
struct RegSho {
    char stock[8]{};
    char action = ' ';
    MERIDIAN_ITCH_STRUCT(RegSho, 'Y') { v(m.stock), v(m.action); }
};
struct MarketParticipant {
    char mpid[4]{};
    char stock[8]{};
    char primary_market_maker = ' ', market_maker_mode = ' ', participant_state = ' ';
    MERIDIAN_ITCH_STRUCT(MarketParticipant, 'L') {
        v(m.mpid), v(m.stock), v(m.primary_market_maker), v(m.market_maker_mode), v(m.participant_state);
    }
};
struct MwcbDecline {  // levels are Price(8)
    std::uint64_t level1 = 0, level2 = 0, level3 = 0;
    MERIDIAN_ITCH_STRUCT(MwcbDecline, 'V') { v(m.level1), v(m.level2), v(m.level3); }
};
struct MwcbStatus {
    char breached_level = ' ';
    MERIDIAN_ITCH_STRUCT(MwcbStatus, 'W') { v(m.breached_level); }
};
struct IpoQuoting {
    char stock[8]{};
    std::uint32_t release_time_s = 0;
    char qualifier = ' ';
    std::uint32_t price4 = 0;
    MERIDIAN_ITCH_STRUCT(IpoQuoting, 'K') { v(m.stock), v(m.release_time_s), v(m.qualifier), v(m.price4); }
};
struct Luld {
    char stock[8]{};
    std::uint32_t ref_px4 = 0, upper_px4 = 0, lower_px4 = 0, extension = 0;
    MERIDIAN_ITCH_STRUCT(Luld, 'J') {
        v(m.stock), v(m.ref_px4), v(m.upper_px4), v(m.lower_px4), v(m.extension);
    }
};
struct OperationalHalt {
    char stock[8]{};
    char market_code = ' ', halt_action = ' ';
    MERIDIAN_ITCH_STRUCT(OperationalHalt, 'h') { v(m.stock), v(m.market_code), v(m.halt_action); }
};
struct DirectListing {
    char stock[8]{};
    char open_eligibility = ' ';
    std::uint32_t min_px4 = 0, max_px4 = 0, near_px4 = 0;
    std::uint64_t near_time = 0;
    std::uint32_t lower_collar_px4 = 0, upper_collar_px4 = 0;
    MERIDIAN_ITCH_STRUCT(DirectListing, 'O') {
        v(m.stock), v(m.open_eligibility), v(m.min_px4), v(m.max_px4), v(m.near_px4), v(m.near_time);
        v(m.lower_collar_px4), v(m.upper_collar_px4);
    }
};
struct AddOrder {
    std::uint64_t ref = 0;
    char side = 'B';
    std::uint32_t shares = 0;
    char stock[8]{};
    std::uint32_t px4 = 0;
    MERIDIAN_ITCH_STRUCT(AddOrder, 'A') { v(m.ref), v(m.side), v(m.shares), v(m.stock), v(m.px4); }
};
struct AddOrderMpid {
    std::uint64_t ref = 0;
    char side = 'B';
    std::uint32_t shares = 0;
    char stock[8]{};
    std::uint32_t px4 = 0;
    char attribution[4]{};
    MERIDIAN_ITCH_STRUCT(AddOrderMpid, 'F') {
        v(m.ref), v(m.side), v(m.shares), v(m.stock), v(m.px4), v(m.attribution);
    }
};
struct OrderExecuted {
    std::uint64_t ref = 0;
    std::uint32_t shares = 0;
    std::uint64_t match = 0;
    MERIDIAN_ITCH_STRUCT(OrderExecuted, 'E') { v(m.ref), v(m.shares), v(m.match); }
};
struct OrderExecutedPrice {
    std::uint64_t ref = 0;
    std::uint32_t shares = 0;
    std::uint64_t match = 0;
    char printable = 'Y';
    std::uint32_t px4 = 0;
    MERIDIAN_ITCH_STRUCT(OrderExecutedPrice, 'C') {
        v(m.ref), v(m.shares), v(m.match), v(m.printable), v(m.px4);
    }
};
struct OrderCancel {
    std::uint64_t ref = 0;
    std::uint32_t shares = 0;  // shares removed
    MERIDIAN_ITCH_STRUCT(OrderCancel, 'X') { v(m.ref), v(m.shares); }
};
struct OrderDelete {
    std::uint64_t ref = 0;
    MERIDIAN_ITCH_STRUCT(OrderDelete, 'D') { v(m.ref); }
};
struct OrderReplace {
    std::uint64_t orig_ref = 0, new_ref = 0;
    std::uint32_t shares = 0, px4 = 0;
    MERIDIAN_ITCH_STRUCT(OrderReplace, 'U') { v(m.orig_ref), v(m.new_ref), v(m.shares), v(m.px4); }
};
struct Trade {  // non-cross trade against a non-displayed order
    std::uint64_t ref = 0;
    char side = 'B';
    std::uint32_t shares = 0;
    char stock[8]{};
    std::uint32_t px4 = 0;
    std::uint64_t match = 0;
    MERIDIAN_ITCH_STRUCT(Trade, 'P') { v(m.ref), v(m.side), v(m.shares), v(m.stock), v(m.px4), v(m.match); }
};
struct CrossTrade {
    std::uint64_t shares = 0;
    char stock[8]{};
    std::uint32_t px4 = 0;
    std::uint64_t match = 0;
    char cross_type = ' ';  // O C H
    MERIDIAN_ITCH_STRUCT(CrossTrade, 'Q') { v(m.shares), v(m.stock), v(m.px4), v(m.match), v(m.cross_type); }
};
struct BrokenTrade {
    std::uint64_t match = 0;
    MERIDIAN_ITCH_STRUCT(BrokenTrade, 'B') { v(m.match); }
};
struct Noii {
    std::uint64_t paired = 0, imbalance = 0;
    char direction = 'N';  // B S N O
    char stock[8]{};
    std::uint32_t far_px4 = 0, near_px4 = 0, ref_px4 = 0;
    char cross_type = ' ', price_variation = ' ';
    MERIDIAN_ITCH_STRUCT(Noii, 'I') {
        v(m.paired), v(m.imbalance), v(m.direction), v(m.stock), v(m.far_px4), v(m.near_px4), v(m.ref_px4);
        v(m.cross_type), v(m.price_variation);
    }
};
struct Rpii {
    char stock[8]{};
    char interest = 'N';
    MERIDIAN_ITCH_STRUCT(Rpii, 'N') { v(m.stock), v(m.interest); }
};
#undef MERIDIAN_ITCH_STRUCT

}  // namespace meridian::feed
