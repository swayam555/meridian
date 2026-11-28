// mer_gateway_crowd: seeded clients over loopback TCP. With --port 0 (default) it starts its own server in process,
// then replays that server's journal and compares the state hash.
#include <cstdio>
#include <exception>
#include <memory>

#include "args.hpp"
#include "crowd.hpp"

using namespace meridian;
using namespace meridian::gateway;

namespace {
double pct(std::vector<double>& v, double q) {
    if (v.empty()) return 0;
    const std::size_t k = std::min(v.size() - 1, static_cast<std::size_t>(q * static_cast<double>(v.size())));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}
}  // namespace

int main(int argc, char** argv) {
    const cli::Args args(argc, argv, {"port", "clients", "orders", "seed", "journal", "symbols"},
                         "mer_gateway_crowd [--port P=0] [--clients N=8] [--orders K=5000] [--seed S=1] "
                         "[--symbols M=2] [--journal DIR (in-process server only)]");
    crowd::CrowdConfig cfg;
    cfg.clients = static_cast<int>(args.num("clients", 8));
    cfg.orders = static_cast<int>(args.num("orders", 5000));
    cfg.seed = static_cast<std::uint64_t>(args.num("seed", 1));
    cfg.n_symbols = static_cast<int>(args.num("symbols", 2));
    const auto port = args.num("port", 0);
    if (cfg.clients < 1 || cfg.clients > 256 || cfg.orders < 1 || cfg.n_symbols < 1 || port > 65535)
        return std::fprintf(stderr, "argument out of range\n"), 2;
    cfg.port = static_cast<std::uint16_t>(port);

    std::unique_ptr<crowd::ScratchDir> scratch;
    std::string journal = args.str("journal", "");
    std::unique_ptr<Server> server;
    try {
        if (cfg.port == 0) {
            if (journal.empty()) {
                scratch = std::make_unique<crowd::ScratchDir>("crowd");
                journal = scratch->path;
            }
            ServerConfig sc;
            sc.journal_dir = journal;
            sc.symbols = crowd::symbols(cfg.n_symbols);
            server = std::make_unique<Server>(sc);
            cfg.port = server->start();
        }
        const std::uint64_t t0 = qc::now_ns();
        const auto ledgers = crowd::run_crowd(cfg);
        const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;

        std::uint64_t sent = 0, acks = 0, rejects = 0, bad = 0, fills = 0, requests = 0, md = 0;
        bool ok = true;
        std::vector<double> rtt;
        for (const auto& l : ledgers) {
            sent += l.sent, acks += l.acks, rejects += l.rejects, bad += l.bad_replies + l.missing;
            fills += l.trades.fills, requests += l.requests, md += l.market_data;
            ok &= l.finished && l.missing == 0 && l.bad_replies == 0;
            rtt.insert(rtt.end(), l.rtt_us.begin(), l.rtt_us.end());
        }
        std::printf("clients=%d new_orders=%llu acks=%llu rejects=%llu cancel/modify=%llu fills=%llu md_msgs=%llu\n",
                    cfg.clients, (unsigned long long)sent, (unsigned long long)acks, (unsigned long long)rejects,
                    (unsigned long long)requests, (unsigned long long)fills, (unsigned long long)md);
        std::printf("lost_or_duplicated=%llu  wall=%.3f s  commands/s=%.0f\n", (unsigned long long)bad, secs,
                    static_cast<double>(sent + requests) / secs);
        std::printf("rtt under load (window %d): p50=%.1f us p99=%.1f us\n", cfg.window, pct(rtt, 0.50), pct(rtt, 0.99));
        if (server) {
            server->stop();
            const auto view = crowd::replay_journal(journal);
            const bool same = view.hash == server->engine_state_hash();
            std::printf("live state_hash=%016llx replay=%016llx (%s)\n", (unsigned long long)server->engine_state_hash(),
                        (unsigned long long)view.hash, same ? "identical" : "DIFFERENT");
            ok &= same && !server->failed();
        }
        std::printf("result: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
