// Engine events -> ITCH messages. Keeps engine OrderId <-> ITCH order reference; a new reference per displayed slice.
//
// Usage: pass the publisher as the sink of Engine::submit and call end_of_command() after EVERY submit. An incoming
// (or re-priced) order only rests once its matching is over, and no event says so, so its A / U / D is held until then.
// The publisher works from events alone. It relies on these engine conventions: Accepted / Replaced / StopTriggered /
// IcebergRefill carry in `leaves` or `qty` the quantity the order can show (0 = not displayed), see publisher.cpp.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "meridian/exchange/types.hpp"
#include "meridian/feed/itch_codec.hpp"

namespace meridian::feed {

struct PublisherConfig {
    std::uint64_t ts_offset_ns = 0;  // added to Event::ts (then truncated to 48 bits)
};

class ItchPublisher final : public exchange::EventSink {
  public:
    using Output = std::function<void(std::span<const std::byte>)>;
    // Locate = SymbolId + 1, price = px * tick_px4. std::invalid_argument if a symbol cannot be represented: id 65535,
    // duplicate id, name over 8 characters, tick_px4 <= 0, min_px < 0, max_px * tick_px4 or max_order_qty over 2^32-1.
    ItchPublisher(const std::vector<exchange::SymbolSpec>&, Output out, PublisherConfig = {});

    void on_event(const exchange::Event&) override;
    void end_of_command();
    void start_of_day(Ts);  // S 'O', R per symbol, S 'S', S 'Q'
    void end_of_day(Ts);    // S 'M', 'E', 'C'

    std::uint64_t ref_of(OrderId) const;  // current reference of the displayed slice, 0 if nothing is displayed
    std::uint64_t messages() const { return messages_; }

  private:
    struct Sym {
        char stock[8];
        std::uint16_t locate;
        Px tick_px4;
        char cross_type;  // 'O', 'C' or 'H': which auction the symbol was last in
    };
    struct Order {
        SymbolId sym;
        Side side;
        Px px;
        Qty leaves;           // total remaining, hidden included
        Qty slice;            // configured iceberg slice, 0 if not an iceberg (or unknown)
        Qty shown;            // shares displayed under `ref`
        std::uint64_t ref;    // 0 = not displayed
    };
    struct Cross {
        SymbolId sym = 0;
        std::uint64_t shares = 0, match = 0;
        Px px = 0;
    };

    template <class M>
    void send(M& m, const Sym& s, Ts ts);
    Sym* sym(SymbolId);
    std::uint32_t px4(const Sym&, Px) const;
    bool part_of_matching(const exchange::Event&) const;
    void flush_pending();
    void flush_cross();
    void add(const Sym&, Order&, Px, Qty);
    void remove(const Sym&, Order&);              // D if displayed
    void execute(const Sym&, Order&, Qty, Seq);   // E on the displayed slice
    void shrink(const Sym&, Order&, Qty shown);   // X down to `shown`
    void system(char code, Ts);

    void on_accepted(const exchange::Event&);
    void on_trade(const exchange::Event&);
    void on_cancelled(const exchange::Event&);
    void on_replaced(const exchange::Event&);
    void on_reentry(const exchange::Event&);  // PegRepriced, StopTriggered
    void on_refill(const exchange::Event&);
    void on_imbalance(const exchange::Event&);
    void on_phase(const exchange::Event&);

    Output out_;
    PublisherConfig cfg_;
    std::vector<Sym> syms_;
    std::vector<std::int32_t> sym_idx_;
    std::unordered_map<OrderId, Order> orders_;  // lookup only, never iterated
    OrderId pending_ = 0;
    Cross cross_;
    Ts now_ = 0;
    std::uint64_t next_ref_ = 1, messages_ = 0;
};

}  // namespace meridian::feed
