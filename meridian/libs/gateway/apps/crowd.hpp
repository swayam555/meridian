// A seeded crowd of gateway clients with client-side ledgers, and the journal-side view of the same run. Shared by
// the loopback and stress tests, the bench and mer_gateway_crowd.
#pragma once
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <qc/timer.hpp>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/gateway/client.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/gateway/server.hpp"
#include "meridian/journal/reader.hpp"

namespace meridian::gateway::crowd {

inline std::vector<exchange::SymbolSpec> symbols(int n) {
    std::vector<exchange::SymbolSpec> v;
    for (int i = 1; i <= n; ++i) {
        exchange::SymbolSpec s;
        s.id = static_cast<SymbolId>(i), s.name = "SYM" + std::to_string(i), s.tick_px4 = 100;
        s.min_px = 1, s.max_px = 10'000, s.ref_px = 100;
        v.push_back(s);
    }
    return v;
}

// A scratch journal directory under the working directory, removed on destruction.
struct ScratchDir {
    std::string path;
    explicit ScratchDir(const std::string& tag) : path("mer_gw_" + tag + "_" + std::to_string(::getpid())) {
        std::filesystem::remove_all(path);
    }
    ~ScratchDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;
};

struct CrowdConfig {
    std::uint16_t port = 0;
    int clients = 4;
    int orders = 5000;  // new orders per client
    int window = 64;    // new orders in flight per client
    int n_symbols = 2;
    std::uint64_t seed = 1;
    SessionConfig session;
    std::chrono::seconds stall{60};  // give up after this long without any message
};

// One owner's trades, comparable between the wire and the journal: a count, quantities and an order-independent sum
// of per-fill hashes.
struct FillTotals {
    std::uint64_t fills = 0, digest = 0;
    Qty buy = 0, sell = 0;
    void add(Seq match, SymbolId sym, OrderId id, Side side, Px px, Qty qty) {
        core::StateHasher h;
        h.u64(match), h.u32(sym), h.u64(id), h.u32(static_cast<std::uint32_t>(side)), h.i64(px), h.i64(qty);
        digest += h.digest();
        ++fills;
        (side == Side::Buy ? buy : sell) += qty;
    }
    friend bool operator==(const FillTotals&, const FillTotals&) = default;
};

struct Ledger {
    OwnerId owner = 0;
    bool connected = false, finished = false;  // finished: Logout came back after everything else
    std::uint64_t sent = 0, acks = 0, rejects = 0, bad_replies = 0;  // bad: duplicate or unknown cl_id
    std::uint64_t missing = 0;                                        // new orders without exactly one reply
    std::uint64_t requests = 0, responses = 0;                        // cancels and modifies
    std::uint64_t market_data = 0, session_rejects = 0;
    FillTotals trades;
    std::vector<double> rtt_us;  // new order sent -> Ack / Reject
};

inline void run_client(const CrowdConfig& cfg, int index, Ledger& led, std::atomic<int>& done) {
    led.owner = static_cast<OwnerId>(index + 1);
    Client client("127.0.0.1", cfg.port, led.owner, "crowd" + std::to_string(index), cfg.session);
    led.connected = client.connect_and_logon(std::chrono::seconds(30));
    if (!led.connected) {
        done.fetch_add(1);
        return;
    }
    auto rng = core::make_stream(cfg.seed, static_cast<std::uint64_t>(index), core::RngPurpose::Crowd);
    auto u = [&](std::int64_t a, std::int64_t b) { return rng.uniform_int(a, b); };
    const std::size_t n = static_cast<std::size_t>(cfg.orders);
    std::vector<std::uint8_t> replies(n, 0);
    std::vector<std::uint64_t> sent_ns(n, 0);
    std::vector<std::pair<OrderId, SymbolId>> live;
    led.rtt_us.reserve(n);
    int outstanding = 0;
    bool got_logout = false;
    std::uint64_t progress = 0;

    auto reply = [&](ClientOrderId cl, bool ack) {
        if (cl == 0 || cl > n || replies[cl - 1]++ != 0) {
            ++led.bad_replies;
            return;
        }
        ++(ack ? led.acks : led.rejects);
        --outstanding;
        led.rtt_us.push_back(static_cast<double>(qc::now_ns() - sent_ns[cl - 1]) * 1e-3);
    };
    auto on_msg = [&](MsgType type, std::span<const std::byte> p) {
        ++progress;
        switch (type) {
            case MsgType::Ack: {
                AckMsg m;
                if (!decode(p, m)) break;
                reply(m.cl_id, true);
                if (live.size() < 256) live.emplace_back(m.order_id, m.sym);
                else live[static_cast<std::size_t>(u(0, 255))] = {m.order_id, m.sym};
                break;
            }
            case MsgType::Reject: {
                RejectMsg m;
                if (!decode(p, m)) break;
                if (m.request == MsgType::NewOrder) reply(m.cl_id, false);
                else ++led.responses;
                break;
            }
            case MsgType::Fill: {
                FillMsg m;
                if (decode(p, m)) led.trades.add(m.match_seq, m.sym, m.order_id, m.side, m.px, m.qty);
                break;
            }
            case MsgType::CancelAck: {
                CancelAckMsg m;
                if (decode(p, m) && m.reason == exchange::CancelReason::User) ++led.responses;
                break;
            }
            case MsgType::ReplaceAck: ++led.responses; break;
            case MsgType::MarketData: ++led.market_data; break;
            case MsgType::SessionReject: ++led.session_rejects; break;
            case MsgType::Logout: got_logout = true; break;
            default: break;
        }
    };

    using SteadyTime = std::chrono::steady_clock;
    auto last_change = SteadyTime::now();
    std::uint64_t seen = 0;
    auto stalled = [&] {
        if (progress != seen) {
            seen = progress;
            last_change = SteadyTime::now();
        }
        return SteadyTime::now() - last_change > cfg.stall;
    };

    ClientOrderId next = 1;
    std::uint64_t request_id = 1ULL << 32;
    bool open = true;
    while (open && (next <= n || outstanding > 0 || led.responses < led.requests) && !stalled()) {
        for (int burst = 0; open && burst < 16 && next <= n && outstanding < cfg.window; ++burst) {
            const int k = static_cast<int>(u(0, 99));
            if (k >= 70 && !live.empty() && led.requests - led.responses < static_cast<std::uint64_t>(cfg.window)) {
                const auto [id, sym] = live[static_cast<std::size_t>(u(0, static_cast<std::int64_t>(live.size()) - 1))];
                ++led.requests;
                open = k < 85 ? client.send_cancel(++request_id, id, sym)
                              : client.send_modify(id, 100 + u(-5, 5), u(1, 10), sym);
                continue;
            }
            NewOrderMsg m;
            m.cl_id = next;
            m.sym = static_cast<SymbolId>(u(1, cfg.n_symbols));
            m.side = u(0, 1) ? Side::Sell : Side::Buy;
            m.px = 100 + u(-5, 5);
            m.qty = u(1, 10);
            const int t = static_cast<int>(u(0, 99));
            if (t < 15) m.tif = exchange::Tif::Ioc;
            else if (t < 18) m.type = exchange::OrdType::Market, m.px = kNoPx, m.tif = exchange::Tif::Ioc;
            else if (t < 20) m.px = 20'000;  // out of range: a Reject
            sent_ns[next - 1] = qc::now_ns();
            ++next, ++led.sent, ++outstanding;
            open = client.send_new(m);
        }
        const bool can_send = next <= n && outstanding < cfg.window;
        if (client.poll(std::chrono::milliseconds(can_send ? 0 : 20), on_msg) < 0) open = false;
    }
    done.fetch_add(1);
    // Others may still trade against this client's resting orders. Once everyone has all replies, every such fill is
    // already queued ahead of this client's Logout.
    last_change = SteadyTime::now();
    while (open && done.load() < cfg.clients && !stalled())
        if (client.poll(std::chrono::milliseconds(5), on_msg) < 0) open = false;
    if (open && client.send_logout()) {
        last_change = SteadyTime::now();
        while (!got_logout && !stalled())
            if (client.poll(std::chrono::milliseconds(20), on_msg) < 0) break;
    }
    led.finished = got_logout && next > n;
    for (std::size_t i = 0; i < n; ++i) led.missing += replies[i] != 1;
}

inline std::vector<Ledger> run_crowd(const CrowdConfig& cfg) {
    std::vector<Ledger> ledgers(static_cast<std::size_t>(cfg.clients));
    std::atomic<int> done{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < cfg.clients; ++i)
        threads.emplace_back(run_client, std::cref(cfg), i, std::ref(ledgers[static_cast<std::size_t>(i)]), std::ref(done));
    for (auto& t : threads) t.join();
    return ledgers;
}

struct ReplayView {
    std::uint64_t hash = 0, records = 0, commands = 0, new_accepted = 0, new_rejected = 0;
    std::map<OwnerId, FillTotals> trades;
};

// Replays a journal into a fresh engine and collects what each owner should have been told.
inline ReplayView replay_journal(const std::string& dir, std::uint32_t max_orders = 1u << 20) {
    ReplayView v;
    auto reader = journal::Reader::open(dir);
    if (!reader) return v;
    exchange::Engine engine({max_orders});
    Sequencer seq(engine, nullptr, [&](const exchange::Event& e) {
        if (e.kind == exchange::Event::Kind::Accepted) ++v.new_accepted;
        if (e.kind == exchange::Event::Kind::Rejected && e.id == 0) ++v.new_rejected;
        if (e.kind != exchange::Event::Kind::Trade) return;
        const exchange::Trade& t = e.trade;
        v.trades[t.taker_owner].add(t.match_seq, t.sym, t.taker, t.taker_side, t.px, t.qty);
        v.trades[t.maker_owner].add(t.match_seq, t.sym, t.maker, opposite(t.taker_side), t.px, t.qty);
    });
    journal::RecordView r;
    while (reader->next(r)) {
        seq.apply(r);
        ++v.records;
        v.commands += r.type == kRecordCommand;
    }
    v.hash = seq.state_hash();
    return v;
}

}  // namespace meridian::gateway::crowd
