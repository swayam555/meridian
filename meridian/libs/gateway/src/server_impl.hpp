// Internal state of the server. server_io.cpp runs the I/O thread, server_engine.cpp the engine thread.
#pragma once
#include <sys/eventfd.h>

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_set>
#include <vector>

#include "meridian/core/spsc_ring.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/gateway/server.hpp"
#include "net.hpp"

namespace meridian::gateway {

// I/O thread -> engine thread.
struct InboundCmd {
    OwnerId owner = 0;
    MsgType request = MsgType::NewOrder;  // NewOrder, Cancel, Modify or Logout
    ClientOrderId cl_id = 0;              // echoed in a Reject
    exchange::Command cmd;
};
// Engine thread -> I/O thread.
struct OutboundMsg {
    OwnerId owner = 0;  // 0 = broadcast to every logged-on session
    MsgType type = MsgType::Heartbeat;
    Payload payload;
};

struct Conn {
    Conn(int fd_, const SessionConfig& cfg, const core::Clock& clock) : fd(fd_), session(0, cfg, clock) {}
    detail::Fd fd;
    FrameParser parser;
    Session session;
    std::size_t out_off = 0;       // bytes of session.out_bytes() already sent
    bool want_write = false;       // EPOLLOUT registered
    bool closing = false;          // flush what is queued, then close
    bool dead = false;             // close at the end of this loop turn
    Ts close_deadline = 0;
    std::uint64_t counted_out = 0;  // frames already added to the stats
    OwnerId owner = 0;              // set once the logon is accepted
};

struct Server::Impl {
    explicit Impl(ServerConfig c) : cfg(std::move(c)) {}
    ServerConfig cfg;
    detail::SteadyClock clock;

    detail::Fd listener, epoll, io_wake, engine_wake;
    std::unique_ptr<core::SpscRing<InboundCmd>> in;
    std::unique_ptr<core::SpscRing<OutboundMsg>> out;
    std::thread io_thread, engine_thread;
    std::atomic<bool> stop_io{false}, stop_engine{false}, io_gone{false}, failed{false};
    std::atomic<std::uint64_t> frames_in{0}, frames_out{0}, bad_frames{0}, disconnects{0}, commands{0};
    std::atomic<std::uint64_t> final_hash{0};

    std::mutex mu;  // guards run_for / stop
    std::condition_variable cv;
    bool started = false, stopping = false, stopped = false;

    // I/O thread only.
    std::vector<std::unique_ptr<Conn>> conns;
    std::map<OwnerId, Conn*> owners;
    std::map<OwnerId, std::unordered_set<ClientOrderId>> cl_ids;
    bool engine_pending = false;  // commands pushed since the last wake-up

    // Engine thread only (constructed before the threads start).
    std::unique_ptr<exchange::Engine> engine;
    std::optional<journal::Writer> wal;
    std::unique_ptr<feed::ItchPublisher> publisher;
    std::unique_ptr<Sequencer> sequencer;
    const InboundCmd* current = nullptr;
    Ts logical_ts = 0;  // command stamp; wall time never enters the journal
    std::size_t unsignalled = 0;

    void io_loop();
    void accept_clients();
    void read_conn(Conn&);
    void handle(Conn&, const FrameHeader&, std::span<const std::byte>, Session::Action);
    void push_inbound(const InboundCmd&);
    void drain_outbound();
    void flush(Conn&);
    void begin_close(Conn&);
    void reap();

    void build_engine();
    void engine_loop();
    void on_event(const exchange::Event&);
    void emit(OwnerId, MsgType, std::span<const std::byte>);

    static void signal(const detail::Fd& fd) {
        const std::uint64_t one = 1;
        [[maybe_unused]] const auto n = ::write(fd.get(), &one, sizeof one);
    }
    static void consume(const detail::Fd& fd) {
        std::uint64_t v = 0;
        [[maybe_unused]] const auto n = ::read(fd.get(), &v, sizeof v);
    }
};

}  // namespace meridian::gateway
