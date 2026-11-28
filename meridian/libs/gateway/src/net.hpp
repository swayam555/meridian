// Internal socket helpers shared by the server and the client. The only wall (steady) clock in the gateway.
#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

#include <qc/timer.hpp>

#include "meridian/core/clock.hpp"

namespace meridian::gateway::detail {

class SteadyClock final : public core::Clock {
  public:
    Ts now() const noexcept override { return static_cast<Ts>(qc::now_ns()); }
};

// Owns a file descriptor.
class Fd {
  public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    Fd(Fd&& o) noexcept : fd_(o.fd_) { o.fd_ = -1; }
    Fd& operator=(Fd&& o) noexcept {
        if (this != &o) {
            reset();
            fd_ = o.fd_;
            o.fd_ = -1;
        }
        return *this;
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { reset(); }
    void reset() noexcept {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }
    int get() const noexcept { return fd_; }
    explicit operator bool() const noexcept { return fd_ >= 0; }

  private:
    int fd_ = -1;
};

inline bool parse_ipv4(const std::string& host, std::uint16_t port, sockaddr_in& out) {
    std::memset(&out, 0, sizeof out);
    out.sin_family = AF_INET;
    out.sin_port = htons(port);
    const std::string h = host == "localhost" ? "127.0.0.1" : host;
    return ::inet_pton(AF_INET, h.c_str(), &out.sin_addr) == 1;
}

inline bool is_loopback(const sockaddr_in& a) { return (ntohl(a.sin_addr.s_addr) >> 24) == 127; }

inline void set_nodelay(int fd) {
    const int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}

[[noreturn]] inline void throw_errno(const char* what) {
    throw std::runtime_error(std::string("gateway: ") + what + ": " + std::strerror(errno));
}

}  // namespace meridian::gateway::detail
