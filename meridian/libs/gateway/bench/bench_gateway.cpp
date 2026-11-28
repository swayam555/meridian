// mer_bench_gateway [--quick] [--out FILE]: parser frames/s, loopback ping RTT through the full server path, and
// orders/s with 8 clients. Loopback on a shared desktop: not co-location numbers.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "../apps/crowd.hpp"
#include "../tests/gw_gen.hpp"
#include "meridian/core/bench.hpp"

using namespace meridian;
using namespace meridian::gateway;

namespace {
void row(const std::string& out, const char* name, const core::BenchStats& s) {
    std::printf("%-22s p50=%9.1f ns  p90=%9.1f  p99=%9.1f  %8.3f M/s\n", name, s.ns_per_op_p50, s.ns_per_op_p90,
                s.ns_per_op_p99, s.mops);
    core::bench_write_csv(out, name, s);
}
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_gateway.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);

    {  // parser over a mixed stream of order-sized frames, fed in 4 KiB chunks
        gwtest::Bytes stream;
        constexpr int kFrames = 4096;
        for (int i = 0; i < kFrames; ++i)
            gwtest::append(stream, gwtest::frame(i % 3 ? MsgType::NewOrder : MsgType::Ack, static_cast<Seq>(i) + 1));
        FrameParser p;
        std::uint64_t sink = 0;
        const std::int64_t batches = quick ? 100 : 1000;
        row(out, "parser_frames", core::bench_batched(
            [&](std::int64_t b) {
                std::int64_t done = 0;
                while (done < b) {
                    for (std::size_t off = 0; off < stream.size() && done < b; off += 4096) {
                        p.feed({stream.data() + off, std::min<std::size_t>(4096, stream.size() - off)});
                        FrameHeader h;
                        std::span<const std::byte> pl;
                        while (p.next(h, pl) == ParseError::None) sink += h.seq, ++done;
                    }
                }
                core::bench_keep(sink);
            }, 4096, batches, 10));
    }
    {  // one ping at a time: send a new order far from the market, wait for its Ack, then cancel it
        ServerConfig sc;
        sc.symbols = crowd::symbols(1);
        sc.market_data = false;
        sc.session.timeout_ns = 60'000'000'000;
        Server server(sc);
        const std::uint16_t port = server.start();
        Client c("127.0.0.1", port, 1, "bench", sc.session);
        if (!c.connect_and_logon(std::chrono::seconds(10))) return std::fprintf(stderr, "logon failed\n"), 1;
        ClientOrderId cl = 0;
        const int pings = quick ? 200 : 1000;
        std::vector<double> rtt;
        for (int i = 0; i < pings + 100; ++i) {
            NewOrderMsg m = gwtest::order(++cl, Side::Buy, 50, 1);
            const std::uint64_t t0 = qc::now_ns();
            c.send_new(m);
            OrderId id = 0;
            while (id == 0)
                if (c.poll(std::chrono::seconds(5), [&](MsgType t, std::span<const std::byte> p) {
                        AckMsg a;
                        if (t == MsgType::Ack && decode(p, a)) id = a.order_id;
                    }) < 0) return std::fprintf(stderr, "connection lost\n"), 1;
            const double us = static_cast<double>(qc::now_ns() - t0) * 1e-3;
            if (i >= 100) rtt.push_back(us);
            c.send_cancel(++cl, id, SymbolId{1});
            bool done = false;
            while (!done) c.poll(std::chrono::seconds(5), [&](MsgType t, std::span<const std::byte>) { done |= t == MsgType::CancelAck; });
        }
        std::sort(rtt.begin(), rtt.end());
        auto q = [&](double f) { return rtt[std::min(rtt.size() - 1, static_cast<std::size_t>(f * static_cast<double>(rtt.size())))]; };
        core::BenchStats s;
        s.ns_per_op_p50 = q(0.5) * 1e3, s.ns_per_op_p90 = q(0.9) * 1e3, s.ns_per_op_p99 = q(0.99) * 1e3;
        s.mops = 1.0 / q(0.5), s.batches = static_cast<std::int64_t>(rtt.size()), s.batch_size = 1;
        row(out, "loopback_rtt@noisy", s);
        c.close();
        server.stop();
    }
    {  // throughput: 8 clients
        ServerConfig sc;
        sc.symbols = crowd::symbols(2);
        sc.market_data = false;
        sc.session.timeout_ns = 60'000'000'000;
        Server server(sc);
        crowd::CrowdConfig cc;
        cc.port = server.start();
        cc.clients = 8;
        cc.orders = quick ? 5000 : 50'000;
        cc.session = sc.session;
        const std::uint64_t t0 = qc::now_ns();
        const auto ledgers = crowd::run_crowd(cc);
        const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
        server.stop();
        std::uint64_t cmds = 0;
        bool ok = true;
        for (const auto& l : ledgers) cmds += l.sent + l.requests, ok &= l.missing == 0 && l.finished;
        core::BenchStats s;
        s.ns_per_op_p50 = s.ns_per_op_p90 = s.ns_per_op_p99 = secs * 1e9 / static_cast<double>(cmds);
        s.mops = static_cast<double>(cmds) / secs * 1e-6, s.batches = 1, s.batch_size = static_cast<std::int64_t>(cmds);
        row(out, "orders_8clients@noisy", s);
        if (!ok) return std::fprintf(stderr, "lost replies\n"), 1;
    }
    return 0;
}
