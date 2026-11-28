// Gateway server: an epoll I/O thread (sockets, parsers, sessions) and an engine thread (journal, engine, ITCH
// publisher) joined by two SPSC rings. Linux only, loopback only, no authentication (see LIMITS.md).
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "meridian/exchange/types.hpp"
#include "meridian/gateway/session.hpp"

namespace meridian::gateway {

struct ServerConfig {
    std::string bind = "127.0.0.1";  // must be in 127.0.0.0/8
    std::uint16_t port = 0;          // 0 = ephemeral
    int max_clients = 256;
    std::string journal_dir;  // empty = no journal; otherwise it must not already hold records
    std::vector<exchange::SymbolSpec> symbols;
    SessionConfig session;
    std::size_t ring_capacity = 1 << 16;  // power of two
    // Additions to ARCHITECTURE 6.6:
    std::uint32_t max_orders = 1u << 20;  // engine pool (replay needs at least as many)
    std::uint64_t journal_segment_bytes = 64ull << 20;
    bool market_data = true;  // broadcast ITCH messages to every logged-on session
};

class Server {
  public:
    struct Stats {
        std::uint64_t frames_in = 0, frames_out = 0, bad_frames = 0, disconnects = 0;
    };

    explicit Server(ServerConfig);
    ~Server();  // stops
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Binds, listens and starts both threads; returns the actual port. Throws std::invalid_argument for a bad
    // configuration (including a non-loopback address) and std::runtime_error for socket or journal failures.
    // A server can be started once.
    std::uint16_t start();
    void run_for(std::chrono::milliseconds);  // blocks for that long, or until stop() from another thread
    // Stops accepting, finishes every command already queued, joins both threads. Idempotent.
    void stop();
    std::uint64_t engine_state_hash() const;  // valid after stop(); 0 before
    std::uint64_t commands() const;           // commands submitted to the engine
    bool failed() const;                      // the engine thread hit a journal or engine error and stopped working
    Stats stats() const;

    struct Impl;

  private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::gateway
