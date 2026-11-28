#include "meridian/gateway/client.hpp"

#include <fcntl.h>
#include <poll.h>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

#include "net.hpp"

namespace meridian::gateway {
namespace {
constexpr Ts kMs = 1'000'000;
constexpr int kSendStallMs = 5000;
constexpr int kMaxChunksPerPoll = 16;
}  // namespace

struct Client::Impl {
    Impl(std::string h, std::uint16_t p, OwnerId o, std::string u, SessionConfig c)
        : host(std::move(h)), port(p), owner(o), user(std::move(u)), cfg(c) {}
    std::string host;
    std::uint16_t port;
    OwnerId owner;
    std::string user;
    SessionConfig cfg;
    detail::SteadyClock clock;
    detail::Fd fd;
    std::unique_ptr<FrameParser> parser;
    std::unique_ptr<Session> session;
    std::unordered_map<ClientOrderId, SymbolId> pending;  // sent, not yet acked (lookup only)
    std::unordered_map<OrderId, SymbolId> live;           // acked orders (lookup only)

    void shut() { fd.reset(); }

    bool wait(short events, int ms) {
        pollfd p{fd.get(), events, 0};
        const int n = ::poll(&p, 1, ms);
        return n > 0;
    }

    bool flush() {
        if (!fd) return false;
        std::vector<std::byte>& buf = session->out_bytes();
        std::size_t off = 0;
        while (off < buf.size()) {
            const ssize_t n = ::send(fd.get(), buf.data() + off, buf.size() - off, MSG_NOSIGNAL);
            if (n > 0) {
                off += static_cast<std::size_t>(n);
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && wait(POLLOUT, kSendStallMs)) {
                continue;
            } else {
                // The peer is gone or stalled. Keep the socket readable: it may still hold the reason.
                buf.clear();
                return false;
            }
        }
        buf.clear();
        return true;
    }

    bool send(MsgType type, std::span<const std::byte> payload) {
        if (!fd || session->dead()) return false;
        session->queue_outbound(type, payload);
        return flush();
    }

    // Keeps the order-id -> symbol map current.
    void track(MsgType type, std::span<const std::byte> payload) {
        if (type == MsgType::Ack) {
            AckMsg m;
            if (!decode(payload, m)) return;
            if (const auto it = pending.find(m.cl_id); it != pending.end()) {
                live[m.order_id] = it->second;
                pending.erase(it);
            }
        } else if (type == MsgType::Reject) {
            RejectMsg m;
            if (decode(payload, m) && m.request == MsgType::NewOrder) pending.erase(m.cl_id);
        } else if (type == MsgType::Fill) {
            FillMsg m;
            if (decode(payload, m) && (m.flags & kFillDone) != 0) live.erase(m.order_id);
        } else if (type == MsgType::CancelAck) {
            CancelAckMsg m;
            if (decode(payload, m) && m.leaves == 0) live.erase(m.order_id);
        }
    }

    int dispatch(const OnMessage& on_msg) {
        int count = 0;
        FrameHeader h;
        std::span<const std::byte> payload;
        std::vector<std::byte> held;
        auto one = [&](Session::Action a, MsgType type, std::span<const std::byte> p) {
            if (a != Session::Action::Deliver) return;
            track(type, p);
            ++count;
            if (on_msg) on_msg(type, p);
        };
        while (parser && fd) {
            const ParseError err = parser->next(h, payload);
            if (err == ParseError::NeedMore) break;
            if (is_fatal(err)) {
                shut();
                break;
            }
            const Session::Action a = session->on_inbound(h, payload);
            one(a, h.type, payload);
            Session::Action b{};
            while (fd && session->next_buffered(h, held, b)) one(b, h.type, held);
            if (session->dead()) break;
        }
        return count;
    }

    // Reads what is available now; false when the peer has closed.
    bool read_available(int& delivered, const OnMessage& on_msg) {
        std::array<std::byte, kReadChunk> rx;
        for (int i = 0; i < kMaxChunksPerPoll && fd; ++i) {
            const ssize_t n = ::recv(fd.get(), rx.data(), rx.size(), MSG_DONTWAIT);
            if (n > 0) {
                parser->feed({rx.data(), static_cast<std::size_t>(n)});
                delivered += dispatch(on_msg);
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                return true;
            } else {
                return false;
            }
        }
        return true;
    }
};

Client::Client(std::string host, std::uint16_t port, OwnerId owner, std::string user, SessionConfig cfg)
    : impl_(std::make_unique<Impl>(std::move(host), port, owner, std::move(user), cfg)) {}
Client::~Client() {
    if (impl_) close();
}
Client::Client(Client&&) noexcept = default;
Client& Client::operator=(Client&&) noexcept = default;

bool Client::connected() const { return static_cast<bool>(impl_->fd); }

bool Client::connect_and_logon(std::chrono::milliseconds timeout) {
    Impl& im = *impl_;
    im.shut();
    sockaddr_in addr{};
    if (!detail::parse_ipv4(im.host, im.port, addr)) return false;
    const Ts deadline = im.clock.now() + timeout.count() * kMs;
    im.fd = detail::Fd(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (!im.fd) return false;
    if (::connect(im.fd.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
        int err = 0;
        socklen_t len = sizeof err;
        if (errno != EINPROGRESS || !im.wait(POLLOUT, static_cast<int>(timeout.count())) ||
            ::getsockopt(im.fd.get(), SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
            im.shut();
            return false;
        }
    }
    detail::set_nodelay(im.fd.get());
    im.parser = std::make_unique<FrameParser>();
    im.session = std::make_unique<Session>(im.owner, im.cfg, im.clock, Session::Role::Client);
    im.pending.clear();
    im.live.clear();
    if (!im.send(MsgType::Hello, encode(HelloMsg{}).view()) ||
        !im.send(MsgType::Logon, encode(make_logon(im.owner, im.user)).view())) {
        im.shut();
        return false;
    }
    bool refused = false;
    while (!refused && !im.session->logged_on() && im.clock.now() < deadline) {
        const int left = static_cast<int>((deadline - im.clock.now()) / kMs) + 1;
        if (poll(std::chrono::milliseconds(std::min(left, 50)),
                 [&](MsgType t, std::span<const std::byte>) { refused |= t == MsgType::SessionReject; }) < 0)
            break;
    }
    if (refused || !im.session->logged_on()) {
        im.shut();
        return false;
    }
    return true;
}

bool Client::send_new(const NewOrderMsg& m) {
    if (!connected()) return false;
    impl_->pending[m.cl_id] = m.sym;
    return impl_->send(MsgType::NewOrder, encode(m).view());
}

bool Client::send_cancel(ClientOrderId request_id, OrderId id, std::optional<SymbolId> sym) {
    if (!connected()) return false;
    const auto it = impl_->live.find(id);
    const SymbolId s = sym ? *sym : it != impl_->live.end() ? it->second : SymbolId{0};
    return impl_->send(MsgType::Cancel, encode(CancelMsg{request_id, id, s}).view());
}

bool Client::send_modify(OrderId id, Px px, Qty qty, std::optional<SymbolId> sym) {
    if (!connected()) return false;
    const auto it = impl_->live.find(id);
    const SymbolId s = sym ? *sym : it != impl_->live.end() ? it->second : SymbolId{0};
    return impl_->send(MsgType::Modify, encode(ModifyMsg{0, id, px, qty, s}).view());
}

bool Client::send_logout() { return connected() && impl_->send(MsgType::Logout, {}); }

int Client::poll(std::chrono::milliseconds timeout, const OnMessage& on_msg) {
    Impl& im = *impl_;
    if (!im.fd) return -1;
    const Ts deadline = im.clock.now() + timeout.count() * kMs;
    const Ts slice = std::max<Ts>(im.cfg.heartbeat_ns / 2 / kMs, 1);
    int delivered = 0;
    bool open = true;
    for (;;) {
        open = im.read_available(delivered, on_msg);
        if (!open || !im.fd || delivered > 0) break;
        // Read first, then run the timers: input waiting in the socket must count as proof of life.
        if (im.session->poll_timers()) {
            open = false;
            break;
        }
        im.flush();
        const Ts left = (deadline - im.clock.now()) / kMs;
        if (left <= 0) break;
        im.wait(POLLIN, static_cast<int>(std::min(left, slice)));
    }
    if (open && im.fd) {
        if (im.session->poll_timers()) open = false;
        else im.flush();
    }
    if (!open || (im.session && im.session->dead())) {
        im.shut();
        if (delivered == 0) return -1;
    }
    return delivered;
}

void Client::close() {
    Impl& im = *impl_;
    if (!im.fd) return;
    if (im.session && im.session->logged_on()) im.send(MsgType::Logout, {});
    im.shut();
}

}  // namespace meridian::gateway
