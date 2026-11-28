// Server: public API and the epoll I/O thread.
#include <fcntl.h>
#include <sys/epoll.h>

#include <algorithm>
#include <array>
#include <stdexcept>

#include "server_impl.hpp"

namespace meridian::gateway {
namespace {
constexpr int kEpollWaitMs = 20;
constexpr Ts kTimerPeriodNs = 5'000'000;
constexpr Ts kCloseGraceNs = 1'000'000'000;

void epoll_set(int ep, int op, int fd, std::uint32_t events, void* tag) {
    epoll_event ev{};
    ev.events = events;
    ev.data.ptr = tag;
    if (::epoll_ctl(ep, op, fd, &ev) != 0) detail::throw_errno("epoll_ctl");
}
}  // namespace

Server::Server(ServerConfig cfg) : impl_(std::make_unique<Impl>(std::move(cfg))) {}
Server::~Server() { stop(); }

std::uint16_t Server::start() {
    Impl& im = *impl_;
    if (im.started) throw std::invalid_argument("gateway: server already started");
    sockaddr_in addr{};
    if (!detail::parse_ipv4(im.cfg.bind, im.cfg.port, addr) || !detail::is_loopback(addr))
        throw std::invalid_argument("gateway: bind must be a 127.0.0.0/8 address (no authentication, no TLS)");
    if (im.cfg.max_clients < 1) throw std::invalid_argument("gateway: max_clients must be positive");
    im.in = std::make_unique<core::SpscRing<InboundCmd>>(im.cfg.ring_capacity);
    im.out = std::make_unique<core::SpscRing<OutboundMsg>>(im.cfg.ring_capacity);

    im.listener = detail::Fd(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (!im.listener) detail::throw_errno("socket");
    const int one = 1;
    ::setsockopt(im.listener.get(), SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (::bind(im.listener.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) detail::throw_errno("bind");
    if (::listen(im.listener.get(), 128) != 0) detail::throw_errno("listen");
    socklen_t len = sizeof addr;
    if (::getsockname(im.listener.get(), reinterpret_cast<sockaddr*>(&addr), &len) != 0) detail::throw_errno("getsockname");

    im.epoll = detail::Fd(::epoll_create1(EPOLL_CLOEXEC));
    im.io_wake = detail::Fd(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    im.engine_wake = detail::Fd(::eventfd(0, EFD_CLOEXEC));
    if (!im.epoll || !im.io_wake || !im.engine_wake) detail::throw_errno("epoll_create1/eventfd");
    epoll_set(im.epoll.get(), EPOLL_CTL_ADD, im.listener.get(), EPOLLIN, &im.listener);
    epoll_set(im.epoll.get(), EPOLL_CTL_ADD, im.io_wake.get(), EPOLLIN, &im.io_wake);

    im.build_engine();  // may throw; no thread is running yet
    im.started = true;
    im.engine_thread = std::thread([&im] { im.engine_loop(); });
    im.io_thread = std::thread([&im] { im.io_loop(); });
    return ntohs(addr.sin_port);
}

void Server::run_for(std::chrono::milliseconds d) {
    std::unique_lock<std::mutex> lock(impl_->mu);
    impl_->cv.wait_for(lock, d, [this] { return impl_->stopping; });
}

void Server::stop() {
    Impl& im = *impl_;
    {
        std::lock_guard<std::mutex> lock(im.mu);
        if (!im.started || im.stopping) return;
        im.stopping = true;
    }
    im.cv.notify_all();
    // I/O first: afterwards no new command can arrive, and the engine drains what is queued.
    im.stop_io.store(true, std::memory_order_release);
    Impl::signal(im.io_wake);
    im.io_thread.join();
    im.stop_engine.store(true, std::memory_order_release);
    Impl::signal(im.engine_wake);
    im.engine_thread.join();
    im.final_hash.store(im.engine->state_hash(), std::memory_order_release);
    if (im.wal) im.wal->flush();
    im.sequencer.reset();
    im.wal.reset();  // releases the journal directory lock
    std::lock_guard<std::mutex> lock(im.mu);
    im.stopped = true;
}

std::uint64_t Server::engine_state_hash() const { return impl_->final_hash.load(std::memory_order_acquire); }
std::uint64_t Server::commands() const { return impl_->commands.load(); }
bool Server::failed() const { return impl_->failed.load(); }
Server::Stats Server::stats() const {
    return {impl_->frames_in.load(), impl_->frames_out.load(), impl_->bad_frames.load(), impl_->disconnects.load()};
}

void Server::Impl::io_loop() {
    std::array<epoll_event, 64> events{};
    Ts last_timers = clock.now();
    while (!stop_io.load(std::memory_order_acquire)) {
        const int n = ::epoll_wait(epoll.get(), events.data(), static_cast<int>(events.size()), kEpollWaitMs);
        if (n < 0 && errno != EINTR) break;
        for (int i = 0; i < n; ++i) {
            void* tag = events[static_cast<std::size_t>(i)].data.ptr;
            const std::uint32_t what = events[static_cast<std::size_t>(i)].events;
            if (tag == &listener) {
                accept_clients();
            } else if (tag == &io_wake) {
                consume(io_wake);
            } else {
                Conn& c = *static_cast<Conn*>(tag);  // conns are destroyed only in reap(), after this loop
                if ((what & (EPOLLIN | EPOLLHUP | EPOLLERR)) != 0 && !c.dead) read_conn(c);
            }
        }
        drain_outbound();
        if (engine_pending) {
            engine_pending = false;
            signal(engine_wake);
        }
        const Ts now = clock.now();
        const bool timers = now - last_timers >= kTimerPeriodNs;
        if (timers) last_timers = now;
        for (auto& c : conns) {
            if (c->dead) continue;
            if (timers && !c->closing && c->session.poll_timers()) c->dead = true;
            flush(*c);
            if (c->closing && (c->session.out_bytes().empty() || now >= c->close_deadline)) c->dead = true;
        }
        reap();
    }
    io_gone.store(true, std::memory_order_release);
    for (auto& c : conns) {
        flush(*c);
        c->dead = true;
    }
    reap();
    listener.reset();
}

void Server::Impl::accept_clients() {
    for (;;) {
        detail::Fd fd(::accept4(listener.get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (!fd) return;
        if (conns.size() >= static_cast<std::size_t>(cfg.max_clients)) continue;  // closed at once
        detail::set_nodelay(fd.get());
        const int raw = fd.get();
        conns.push_back(std::make_unique<Conn>(-1, cfg.session, clock));
        conns.back()->fd = std::move(fd);
        epoll_set(epoll.get(), EPOLL_CTL_ADD, raw, EPOLLIN, conns.back().get());
    }
}

// One chunk per readiness event, so a fast sender cannot starve the others (epoll is level triggered).
void Server::Impl::read_conn(Conn& c) {
    std::array<std::byte, kReadChunk> rx;
    const ssize_t n = ::recv(c.fd.get(), rx.data(), rx.size(), 0);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        c.dead = true;
        return;
    }
    if (n < 0 || c.closing) return;  // input is discarded while closing
    c.parser.feed({rx.data(), static_cast<std::size_t>(n)});
    FrameHeader h;
    std::span<const std::byte> payload;
    std::vector<std::byte> held;
    while (!c.dead && !c.closing) {
        const ParseError err = c.parser.next(h, payload);
        if (err == ParseError::NeedMore) break;
        if (is_fatal(err)) {
            bad_frames.fetch_add(1);
            c.session.refuse(err == ParseError::BadVersion ? SessionRejectReason::BadVersion : SessionRejectReason::BadFrame,
                             h.seq);
            begin_close(c);
            break;
        }
        frames_in.fetch_add(1);
        if (err != ParseError::None) bad_frames.fetch_add(1);  // the session answers with a SessionReject
        handle(c, h, payload, c.session.on_inbound(h, payload));
        Session::Action action{};
        while (!c.dead && !c.closing && c.session.next_buffered(h, held, action)) handle(c, h, held, action);
    }
}

void Server::Impl::handle(Conn& c, const FrameHeader& h, std::span<const std::byte> payload, Session::Action action) {
    if (action == Session::Action::Disconnect) return begin_close(c);
    if (action != Session::Action::Deliver) return;
    InboundCmd in_cmd;
    in_cmd.owner = c.owner;
    in_cmd.request = h.type;
    exchange::Command& cmd = in_cmd.cmd;
    switch (h.type) {
        case MsgType::Logon: {
            const OwnerId who = c.session.owner();
            if (owners.contains(who)) {
                c.session.refuse(SessionRejectReason::DuplicateOwner, h.seq);
                return begin_close(c);
            }
            c.owner = who;
            owners.emplace(who, &c);
            c.session.set_cl_id_store(&cl_ids[who]);
            c.session.accept_logon();
            return;
        }
        case MsgType::NewOrder: {
            NewOrderMsg m;
            if (!decode(payload, m)) return;
            cmd.kind = exchange::Command::Kind::New;
            cmd.n = to_new_order(m, c.owner);
            in_cmd.cl_id = m.cl_id;
            break;
        }
        case MsgType::Cancel: {
            CancelMsg m;
            if (!decode(payload, m)) return;
            cmd.kind = exchange::Command::Kind::Cancel;
            cmd.c = {m.sym, c.owner, m.order_id};
            in_cmd.cl_id = m.cl_id;
            break;
        }
        case MsgType::Modify: {
            ModifyMsg m;
            if (!decode(payload, m)) return;
            cmd.kind = exchange::Command::Kind::Modify;
            cmd.m = {m.sym, c.owner, m.order_id, m.px, m.qty};
            in_cmd.cl_id = m.cl_id;
            break;
        }
        case MsgType::Logout: break;  // goes through the engine so that every earlier reply is sent first
        default: return;
    }
    push_inbound(in_cmd);
}

void Server::Impl::push_inbound(const InboundCmd& cmd) {
    // If the engine is behind, keep draining its output so the two rings cannot deadlock.
    while (!in->try_push(cmd)) {
        signal(engine_wake);
        drain_outbound();
        if (failed.load(std::memory_order_acquire)) return;
        std::this_thread::yield();
    }
    engine_pending = true;
}

void Server::Impl::drain_outbound() {
    OutboundMsg m;
    for (std::size_t k = 0; k < out->capacity() && out->try_pop(m); ++k) {
        auto deliver = [&](Conn& c) {
            if (c.dead || c.closing) return;
            c.session.queue_outbound(m.type, m.payload.view());
            if (c.session.dead()) c.dead = true;  // slow consumer
        };
        if (m.owner == 0) {
            for (auto& [owner, c] : owners) deliver(*c);
        } else if (const auto it = owners.find(m.owner); it != owners.end()) {
            Conn& c = *it->second;
            deliver(c);
            if (m.type == MsgType::Logout) begin_close(c);
        }
    }
}

void Server::Impl::begin_close(Conn& c) {
    if (c.closing) return;
    c.closing = true;
    c.close_deadline = clock.now() + kCloseGraceNs;
    if (c.owner != 0) {  // free the owner id now so the client can log on again
        owners.erase(c.owner);
        c.owner = 0;
    }
}

void Server::Impl::flush(Conn& c) {
    std::vector<std::byte>& buf = c.session.out_bytes();
    while (c.out_off < buf.size()) {
        const ssize_t n = ::send(c.fd.get(), buf.data() + c.out_off, buf.size() - c.out_off, MSG_NOSIGNAL);
        if (n > 0) {
            c.out_off += static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) c.dead = true;
            break;
        }
    }
    if (c.out_off == buf.size()) {
        buf.clear();
        c.out_off = 0;
    } else if (c.out_off > buf.size() / 2) {
        buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(c.out_off));
        c.out_off = 0;
    }
    const bool want = !buf.empty();
    if (want != c.want_write && !c.dead) {
        c.want_write = want;
        epoll_set(epoll.get(), EPOLL_CTL_MOD, c.fd.get(), want ? EPOLLIN | EPOLLOUT : EPOLLIN, &c);
    }
    frames_out.fetch_add(c.session.frames_sent() - c.counted_out);
    c.counted_out = c.session.frames_sent();
}

void Server::Impl::reap() {
    std::erase_if(conns, [this](const std::unique_ptr<Conn>& c) {
        if (!c->dead) return false;
        if (c->owner != 0) owners.erase(c->owner);
        // Discard unread input so that close() does not reset the connection and lose a queued SessionReject.
        std::array<std::byte, 4096> sink;
        for (int i = 0; i < 64 && ::recv(c->fd.get(), sink.data(), sink.size(), MSG_DONTWAIT) > 0; ++i) {}
        ::shutdown(c->fd.get(), SHUT_WR);
        disconnects.fetch_add(1);
        return true;  // closing the fd also removes it from epoll
    });
}

}  // namespace meridian::gateway
