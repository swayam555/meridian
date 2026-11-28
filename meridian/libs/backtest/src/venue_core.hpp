// Shared machinery of the two venues (internal): the strategy-side event queue, latency draws and ordering,
// accounting, equity sampling and the result. A venue derives from Core and supplies on_arrival() (an order message
// reaching the exchange) and mark().
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <queue>
#include <span>
#include <unordered_map>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/ledger.hpp"
#include "meridian/backtest/strategy.hpp"
#include "meridian/exchange/book_view.hpp"

namespace meridian::backtest::detail {

inline constexpr int kMaxSnapLevels = 16;

// A copy of the top levels of one book, readable through the BookView interface. Prices outside the captured depth
// read as quantity 0; queue_ahead is unknown (-1).
class BookSnapshot final : public exchange::detail::IBook {
  public:
    void capture(const exchange::BookView& b, int levels);
    // For venues that rebuild books themselves: levels best first (px in strategy ticks).
    void assign(std::span<const exchange::Level> bids, std::span<const exchange::Level> asks, Px last, exchange::Phase);
    [[nodiscard]] exchange::BookView view() const { return exchange::BookView(this); }

    Px best_bid() const override { return n_[0] ? lv_[0][0].px : kNoPx; }
    Px best_ask() const override { return n_[1] ? lv_[1][0].px : kNoPx; }
    Qty qty_at(Side s, Px p) const override;
    int depth(Side s, std::span<exchange::Level> out) const override;
    std::int64_t queue_ahead(OrderId) const override { return -1; }
    Px last_trade_px() const override { return last_; }
    exchange::Phase phase() const override { return phase_; }

  private:
    std::array<std::array<exchange::Level, kMaxSnapLevels>, 2> lv_{};
    int n_[2] = {0, 0};
    Px last_ = kNoPx;
    exchange::Phase phase_ = exchange::Phase::Continuous;
};

struct Outbound {
    enum class Kind : std::uint8_t { New, Cancel, Modify } kind = Kind::New;
    exchange::NewOrder n;  // New
    ClientOrderId cl = 0;  // Cancel / Modify target
    SymbolId sym = 0;
    Px px = 0;
    Qty qty = 0;
};

enum class QKind : std::uint8_t { Md, Ack, Reject, Cancelled, Fill, Timer, Arrive, Sample };

struct QEvent {
    Ts ts = 0;
    std::uint64_t seq = 0;
    QKind kind = QKind::Md;
    SymbolId sym = 0;
    ClientOrderId cl = 0;
    OrderId id = 0;
    exchange::Reject rej = exchange::Reject::None;
    std::uint64_t tag = 0;
    FillReport fill;
    bool operator>(const QEvent& o) const noexcept { return ts != o.ts ? ts > o.ts : seq > o.seq; }
};

struct MdItem {
    SymbolId sym = 0;
    bool book = false;
    BookSnapshot snap;
    std::vector<exchange::Trade> trades;
};

class Core : public OrderSink {
  public:
    Core(const RunConfig&, Strategy&, LatencyModel&, Ts end);
    ~Core() override = default;

    // OrderSink
    ClientOrderId send(const exchange::NewOrder&) override;
    void cancel(ClientOrderId) override;
    void modify(ClientOrderId, Px, Qty) override;
    void set_timer(Ts at, std::uint64_t tag) override;
    Ts now() const override { return now_; }

    // ---- driver side ----
    void begin(Ts start);                         // clock = start, strategy.on_start, first equity sample
    [[nodiscard]] Ts next_q_ts() const;           // kNoTime if the queue is empty
    void process_q(Ts limit, bool inclusive);     // runs queued events with ts <= (or <) limit
    BacktestResult finish(std::uint64_t market_hash);  // final sample, on_end, hash
    static constexpr Ts kNoTime = INT64_MAX;
    [[nodiscard]] Ts sample_cap() const { return window_cap_; }

    // ---- exchange side: everything stamped with the exchange time `ts` of the cause ----
    void md_publish(Ts ts, SymbolId, const BookSnapshot* snap, std::vector<exchange::Trade>&& trades);
    void respond_ack(Ts ts, SymbolId, ClientOrderId, OrderId);
    void respond_reject(Ts ts, SymbolId, ClientOrderId, exchange::Reject);
    void respond_cancel(Ts ts, SymbolId, ClientOrderId, OrderId);
    void fill(Ts ts, SymbolId, ClientOrderId, OrderId, Side, Px, Qty, bool maker, bool done);
    void bind_order(ClientOrderId, OrderId);
    [[nodiscard]] ClientOrderId cl_of(OrderId) const;   // 0 if unknown
    [[nodiscard]] OrderId id_of(ClientOrderId) const;   // 0 if not (yet) accepted
    [[nodiscard]] SymbolId sym_of(ClientOrderId) const;
    [[nodiscard]] bool known_cl(ClientOrderId c) const { return c >= 1 && c <= own_.size(); }
    [[nodiscard]] const RunConfig& cfg() const { return cfg_; }
    [[nodiscard]] const Ledger& ledger() const { return ledger_; }

  protected:
    virtual void on_arrival(const Outbound&) = 0;
    virtual double mark(SymbolId) = 0;
    Ts now_ = 0;

  private:
    struct Own {
        SymbolId sym = 0;
        OrderId id = 0;
    };
    void push_q(QEvent e);
    void push_outbound(Outbound&&);
    Ts feedback_time(Ts ts, Ts floor, Ts draw, Ts& last);
    void take_sample(Ts t);

    RunConfig cfg_;
    Strategy& strat_;
    LatencyModel& lat_;
    Ts end_;
    qc::RngStream lat_rng_;
    Ledger ledger_;
    BacktestResult res_;
    std::priority_queue<QEvent, std::vector<QEvent>, std::greater<>> q_;
    std::deque<Outbound> out_;
    std::deque<MdItem> md_;
    std::vector<Own> own_;                           // index = cl_id - 1
    std::unordered_map<OrderId, ClientOrderId> id_to_cl_;  // lookup only, never iterated
    std::uint64_t seq_ = 0;
    Ts last_arrival_ = 0, last_md_ = 0, last_resp_ = 0, next_sample_ = 0, last_sample_ts_ = -1;
    Ts md_floor_, ack_floor_, window_cap_;
    bool begun_ = false;
};

}  // namespace meridian::backtest::detail
