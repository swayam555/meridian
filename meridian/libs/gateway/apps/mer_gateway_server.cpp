// mer_gateway_server: the gateway on 127.0.0.1. Runs until SIGINT / SIGTERM, or for --seconds.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <exception>

#include "args.hpp"
#include "crowd.hpp"

using namespace meridian::gateway;

namespace {
std::atomic<bool> g_stop{false};
void on_signal(int) { g_stop.store(true); }
}  // namespace

int main(int argc, char** argv) {
    const cli::Args args(argc, argv, {"port", "journal", "seconds", "symbols", "no-md"},
                         "mer_gateway_server [--port P=0] [--journal DIR] [--seconds N=0] [--symbols K=2] [--no-md]");
    ServerConfig cfg;
    const auto port = args.num("port", 0);
    if (port > 65535) return std::fprintf(stderr, "port out of range\n"), 2;
    cfg.port = static_cast<std::uint16_t>(port);
    cfg.journal_dir = args.str("journal", "");
    cfg.symbols = crowd::symbols(static_cast<int>(args.num("symbols", 2)));
    cfg.market_data = !args.has("no-md");
    const std::int64_t seconds = args.num("seconds", 0);
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    try {
        Server server(cfg);
        const std::uint16_t actual = server.start();
        std::printf("listening on 127.0.0.1:%u (journal: %s)\n", actual,
                    cfg.journal_dir.empty() ? "none" : cfg.journal_dir.c_str());
        std::fflush(stdout);
        const std::uint64_t t0 = qc::now_ns();
        while (!g_stop.load() && !server.failed() &&
               (seconds == 0 || qc::now_ns() - t0 < static_cast<std::uint64_t>(seconds) * 1'000'000'000ULL))
            server.run_for(std::chrono::milliseconds(100));
        server.stop();
        const auto s = server.stats();
        std::printf("commands=%llu frames_in=%llu frames_out=%llu bad_frames=%llu disconnects=%llu\n",
                    (unsigned long long)server.commands(), (unsigned long long)s.frames_in,
                    (unsigned long long)s.frames_out, (unsigned long long)s.bad_frames,
                    (unsigned long long)s.disconnects);
        std::printf("engine state_hash=%016llx\n", (unsigned long long)server.engine_state_hash());
        return server.failed() ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
