// Test-local adapters (TESTPLAN I-2, DEMO act 4): a gateway::Client seen as a backtest venue. A WireClient keeps an L3
// book from the market-data messages, a ledger of replies and fills, and the cl_id <-> OrderId map; WireStrategy
// gateway_drivers.hpp puts a backtest::Strategy or a ZI policy on top. One thread per client.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <qc/timer.hpp>

#include "../../libs/gateway/apps/crowd.hpp"
#include "meridian/feed/itch_codec.hpp"
#include "meridian/feed/l3_book.hpp"

namespace meridian::wire {
namespace gw = meridian::gateway;
namespace ex = meridian::exchange;

// Ticks view of one symbol of the L3 builder (locate = sym + 1, price = px4 / tick_px4).
class L3View final : public ex::detail::IBook {
  public:
    L3View(const feed::L3BookBuilder& b, SymbolId sym, Px tick_px4)
        : b_(b), locate_(static_cast<std::uint16_t>(sym + 1)), tick_(tick_px4) {}
    Px best_bid() const override { return ticks(b_.best_bid(locate_)); }
    Px best_ask() const override { return ticks(b_.best_ask(locate_)); }
    Qty qty_at(Side s, Px p) const override {
        ex::Level lv[64];
        const int n = depth(s, lv);
        for (int i = 0; i < n; ++i)
            if (lv[i].px == p) return lv[i].qty;
        return 0;
    }
    int depth(Side s, std::span<ex::Level> out) const override {
        const int n = b_.depth(locate_, s, out);
        for (int i = 0; i < n; ++i) out[static_cast<std::size_t>(i)].px /= tick_;
        return n;
    }
    std::int64_t queue_ahead(OrderId) const override { return -1; }
    Px last_trade_px() const override { return kNoPx; }
    ex::Phase phase() const override { return ex::Phase::Continuous; }

  private:
    [[nodiscard]] Px ticks(Px px4) const { return px4 == kNoPx ? kNoPx : px4 / tick_; }
    const feed::L3BookBuilder& b_;
    std::uint16_t locate_;
    Px tick_;
};

struct Own {
    ClientOrderId cl = 0;
    Side side = Side::Buy;
};

class WireClient {
  public:
    WireClient(std::uint16_t port, OwnerId owner, const gw::SessionConfig& cfg)
        : cli("127.0.0.1", port, owner, "wire" + std::to_string(owner), cfg), owner_(owner), view_(book, 1, 100) {}
    virtual ~WireClient() = default;

    bool connect() { return cli.connect_and_logon(std::chrono::seconds(30)); }

    ClientOrderId send_new(gw::NewOrderMsg m) {
        m.cl_id = ++next_cl_;
        pending_[m.cl_id] = Pending{qc::now_ns(), m.side};
        ++ledger.sent;
        open_ = cli.send_new(m);
        return m.cl_id;
    }
    void cancel_order(OrderId id) {
        ++ledger.requests;
        open_ = cli.send_cancel(++request_, id, SymbolId{1});
    }
    void modify_order(OrderId id, Px px, Qty qty) {
        ++ledger.requests;
        open_ = cli.send_modify(id, px, qty, SymbolId{1});
    }
    // Delivers whatever has arrived. False once the connection is gone. Wait at least 2 ms to block: Client::poll
    // truncates the remaining time to whole milliseconds, so a 1 ms wait returns at once and the loop would spin.
    bool poll(std::chrono::milliseconds wait) {
        md_ = false;
        const int n = cli.poll(wait, [this](gw::MsgType t, std::span<const std::byte> p) { dispatch(t, p); });
        if (n < 0) open_ = false;
        else if (md_) on_book(ex::BookView(&view_));
        return open_;
    }
    // Waits until every new order has its reply, then until all `n` clients sharing `done` are there (others may still
    // trade against our resting orders), then logs out and drains to the server's Logout.
    void finish(std::atomic<int>& done, int n) {
        const std::uint64_t t0 = qc::now_ns();
        auto timed_out = [&] { return qc::now_ns() - t0 > 30'000'000'000ULL; };
        stopping_ = true;
        while (open_ && !pending_.empty() && !timed_out()) poll(std::chrono::milliseconds(2));
        done.fetch_add(1);
        while (open_ && done.load() < n && !timed_out()) poll(std::chrono::milliseconds(2));
        if (open_ && cli.send_logout())
            while (!got_logout_ && !timed_out())
                if (cli.poll(std::chrono::milliseconds(2),
                             [this](gw::MsgType t, std::span<const std::byte> p) { dispatch(t, p); }) < 0)
                    break;
        ledger.finished = got_logout_;
        ledger.missing = pending_.size();
        ledger.owner = owner_;
    }

    gw::Client cli;
    feed::L3BookBuilder book;
    gw::crowd::Ledger ledger;

  protected:
    virtual void on_book(const ex::BookView&) {}
    virtual void on_ack(const gw::AckMsg&) {}
    virtual void on_reject(ClientOrderId /*order cl_id*/, ex::Reject) {}
    virtual void on_fill(const gw::FillMsg&, const Own&) {}
    virtual void on_cancelled(const gw::CancelAckMsg&) {}
    virtual void on_replaced(const gw::ReplaceAckMsg&) {}

    std::unordered_map<OrderId, Own> own_;  // lookup only
    OwnerId owner_;
    bool stopping_ = false;

  private:
    struct Pending {
        std::uint64_t sent_ns = 0;
        Side side = Side::Buy;
    };
    // Returns false (and counts a bad reply) for an unknown or already answered cl_id.
    bool answered(ClientOrderId cl, bool ack, Side* side) {
        const auto it = pending_.find(cl);
        if (it == pending_.end()) {
            ++ledger.bad_replies;
            return false;
        }
        ledger.rtt_us.push_back(static_cast<double>(qc::now_ns() - it->second.sent_ns) * 1e-3);
        if (side) *side = it->second.side;
        pending_.erase(it);
        ++(ack ? ledger.acks : ledger.rejects);
        return true;
    }
    void dispatch(gw::MsgType type, std::span<const std::byte> p) {
        switch (type) {
            case gw::MsgType::MarketData:
                (void)feed::decode_one(p, book);
                ++ledger.market_data;
                md_ = true;
                break;
            case gw::MsgType::Ack: {
                gw::AckMsg m;
                if (!gw::decode(p, m) || !answered(m.cl_id, true, nullptr)) break;
                own_[m.order_id] = Own{m.cl_id, m.side};
                on_ack(m);
                break;
            }
            case gw::MsgType::Reject: {
                gw::RejectMsg m;
                if (!gw::decode(p, m)) break;
                const auto why = static_cast<ex::Reject>(m.reason);
                if (m.request == gw::MsgType::NewOrder) {
                    if (answered(m.cl_id, false, nullptr)) on_reject(m.cl_id, why);
                    break;
                }
                ++ledger.responses;
                const auto it = own_.find(m.order_id);
                if (it != own_.end()) on_reject(it->second.cl, why);
                break;
            }
            case gw::MsgType::Fill: {
                gw::FillMsg m;
                if (!gw::decode(p, m)) break;
                ledger.trades.add(m.match_seq, m.sym, m.order_id, m.side, m.px, m.qty);
                const auto it = own_.find(m.order_id);
                on_fill(m, it != own_.end() ? it->second : Own{0, m.side});
                break;
            }
            case gw::MsgType::CancelAck: {
                gw::CancelAckMsg m;
                if (!gw::decode(p, m)) break;
                if (m.reason == ex::CancelReason::User) ++ledger.responses;
                on_cancelled(m);
                break;
            }
            case gw::MsgType::ReplaceAck: {
                gw::ReplaceAckMsg m;
                if (!gw::decode(p, m)) break;
                ++ledger.responses;
                on_replaced(m);
                break;
            }
            case gw::MsgType::SessionReject: ++ledger.session_rejects; break;
            case gw::MsgType::Logout: got_logout_ = true; break;
            default: break;
        }
    }

    L3View view_;
    std::unordered_map<ClientOrderId, Pending> pending_;  // lookup only
    ClientOrderId next_cl_ = 0, request_ = 1ULL << 32;
    bool open_ = true, md_ = false, got_logout_ = false;
};

}  // namespace meridian::wire
