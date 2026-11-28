// Server: the engine thread (journal -> engine -> ITCH publisher -> replies).
#include <cstdio>
#include <exception>
#include <stdexcept>

#include "meridian/journal/reader.hpp"
#include "server_impl.hpp"

namespace meridian::gateway {
namespace {
constexpr std::size_t kSignalEvery = 64;  // replies queued before the I/O thread is woken mid-burst
}

void Server::Impl::build_engine() {
    engine = std::make_unique<exchange::Engine>(exchange::EngineConfig{cfg.max_orders});
    if (!cfg.journal_dir.empty()) {
        journal::Options opt;
        opt.dir = cfg.journal_dir;
        opt.segment_bytes = cfg.journal_segment_bytes;
        wal = journal::Writer::open(opt);
        if (!wal) throw std::runtime_error("gateway: journal directory is locked by another writer");
        if (wal->next_seq() != 1)
            throw std::invalid_argument("gateway: journal directory already holds records; use an empty one");
    }
    if (cfg.market_data) {
        publisher = std::make_unique<feed::ItchPublisher>(cfg.symbols, [this](std::span<const std::byte> m) {
            emit(0, MsgType::MarketData, m);
        });
    }
    sequencer = std::make_unique<Sequencer>(
        *engine, wal ? &*wal : nullptr,
        [this](const exchange::Event& e) {
            on_event(e);
            if (publisher) publisher->on_event(e);
        },
        [this] {
            if (publisher) publisher->end_of_command();
        });
    for (const auto& s : cfg.symbols) sequencer->add_symbol(s);
}

void Server::Impl::emit(OwnerId owner, MsgType type, std::span<const std::byte> payload) {
    if (payload.size() > kMaxPayload) return;  // cannot happen: ITCH messages are at most 50 bytes
    OutboundMsg m;
    m.owner = owner;
    m.type = type;
    m.payload.size = static_cast<std::uint8_t>(payload.size());
    for (std::size_t i = 0; i < payload.size(); ++i) m.payload.data[i] = payload[i];
    while (!out->try_push(m)) {
        if (io_gone.load(std::memory_order_acquire)) return;  // shutting down: nobody left to tell
        signal(io_wake);
        std::this_thread::yield();
    }
    if (++unsignalled >= kSignalEvery) {
        unsignalled = 0;
        signal(io_wake);
    }
}

void Server::Impl::on_event(const exchange::Event& e) {
    using Kind = exchange::Event::Kind;
    switch (e.kind) {
        case Kind::Accepted:
            emit(e.owner, MsgType::Ack, encode(AckMsg{e.cl_id, e.id, e.sym, e.side, e.px, e.qty, e.leaves}).view());
            break;
        case Kind::Rejected:  // every rejection answers the command being processed
            emit(current->owner, MsgType::Reject,
                 encode(RejectMsg{current->cl_id, e.id, current->request, static_cast<std::uint16_t>(e.reject)}).view());
            break;
        case Kind::Trade: {
            const exchange::Trade& t = e.trade;
            FillMsg f{t.taker, t.match_seq, t.sym, t.taker_side, t.px, t.qty, 0};
            const std::uint8_t auction = t.auction ? kFillAuction : 0;
            f.flags = static_cast<std::uint8_t>(auction | (t.taker_done ? kFillDone : 0));
            emit(t.taker_owner, MsgType::Fill, encode(f).view());
            f.order_id = t.maker;
            f.side = opposite(t.taker_side);
            f.flags = static_cast<std::uint8_t>(auction | kFillMaker | (t.maker_done ? kFillDone : 0));
            emit(t.maker_owner, MsgType::Fill, encode(f).view());
            break;
        }
        case Kind::Cancelled:
            emit(e.owner, MsgType::CancelAck, encode(CancelAckMsg{e.cl_id, e.id, e.qty, e.leaves, e.cancel}).view());
            break;
        case Kind::Replaced:
            emit(e.owner, MsgType::ReplaceAck, encode(ReplaceAckMsg{e.cl_id, e.id, e.px, e.qty, e.leaves}).view());
            break;
        default: break;  // book-level events reach clients through market data only
    }
}

void Server::Impl::engine_loop() {
    try {
        InboundCmd c;
        for (;;) {
            // Read the stop flag before draining: whatever was queued before it was set is then processed.
            const bool last_pass = stop_engine.load(std::memory_order_acquire);
            bool worked = false;
            while (in->try_pop(c)) {
                worked = true;
                if (c.request == MsgType::Logout) {
                    emit(c.owner, MsgType::Logout, {});
                    continue;
                }
                current = &c;
                c.cmd.ts = ++logical_ts;
                sequencer->submit(c.cmd);
                current = nullptr;
                commands.fetch_add(1);
            }
            if (worked) {
                unsignalled = 0;
                signal(io_wake);
            }
            if (last_pass) break;
            if (!worked) consume(engine_wake);  // blocks; a push is always followed by a signal
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "gateway: engine thread stopped: %s\n", e.what());
        failed.store(true, std::memory_order_release);
        InboundCmd drop;
        while (!stop_engine.load(std::memory_order_acquire)) {
            while (in->try_pop(drop)) {}
            consume(engine_wake);
        }
    }
}

}  // namespace meridian::gateway
