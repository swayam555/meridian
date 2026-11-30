// Act 4 (DEMO H4, H5): the gateway on 127.0.0.1 with a ZI crowd and an Avellaneda-Stoikov market maker over TCP, the
// journal replayed twice and from snapshots, a SIGKILL mid-run with recovery, and a 16-client flood for throughput.
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <thread>

#include <qc/csv.hpp>

#include "../tests/integration/gateway_drivers.hpp"
#include "demo_acts.hpp"
#include "meridian/journal/recovery.hpp"
#include "meridian/mm/mm_strategy.hpp"

namespace meridian::demo {
namespace gw = meridian::gateway;

namespace {
gw::SessionConfig patient() {
    gw::SessionConfig c;
    c.timeout_ns = 60'000'000'000;
    return c;
}
gw::ServerConfig server_config(const std::string& journal) {
    gw::ServerConfig sc;
    sc.bind = "127.0.0.1";
    sc.journal_dir = journal;
    sc.symbols = gw::crowd::symbols(1);
    sc.session = patient();
    sc.journal_segment_bytes = 8ull << 20;
    return sc;
}
std::string fresh_dir(const Ctx& c, const std::string& name) {
    const std::string d = out_path(c, name + "_" + std::to_string(::getpid()));
    std::filesystem::remove_all(d);
    return d;
}
double quantile(std::vector<double>& v, double q) {
    if (v.empty()) return 0.0;
    const auto k = std::min(v.size() - 1, static_cast<std::size_t>(q * static_cast<double>(v.size())));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

struct ReplayCheck {
    std::uint64_t hash = 0, records = 0;
    bool ok = false;
    double records_per_s = 0.0;
};
// Two full replays and `snaps` snapshot-plus-tail reconstructions of a journal.
ReplayCheck replay_check(const std::string& dir, int snaps) {
    ReplayCheck out;
    auto reader = journal::Reader::open(dir);
    if (!reader || reader->last_seq() == 0) return out;
    const Seq last = reader->last_seq();
    exchange::Engine a({1u << 20}), b({1u << 20});
    gw::Sequencer sa(a, nullptr), sb(b, nullptr);
    const std::uint64_t t0 = qc::now_ns();
    const auto ra = journal::replay(*reader, sa);
    out.records_per_s = static_cast<double>(ra.records) / (static_cast<double>(qc::now_ns() - t0) * 1e-9);
    reader->rewind();
    const auto rb = journal::replay(*reader, sb);
    out.hash = ra.state_hash, out.records = ra.records;
    out.ok = ra.state_hash == rb.state_hash && ra.records == rb.records;
    for (int k = 1; k <= snaps; ++k) {
        const Seq at = std::max<Seq>(1, last * static_cast<Seq>(k) / static_cast<Seq>(snaps + 1));
        exchange::Engine head({1u << 20}), tail({1u << 20});
        gw::Sequencer sh(head, nullptr), st(tail, nullptr);
        reader->rewind();
        journal::replay(*reader, sh, 0, at);
        const auto snap = journal::take_snapshot(sh, at);
        st.load(snap.state);
        reader->rewind();
        journal::replay(*reader, st, at + 1);
        out.ok &= st.state_hash() == out.hash;
    }
    return out;
}

// Runs a server and a flooding crowd in a child process, SIGKILLs it, recovers and replays. Must be called while this
// process is single threaded. The child cannot outlive the parent (PDEATHSIG, alarm).
bool kill_nine(const Ctx& c, qc::CsvWriter& csv) {
    const std::string dir = fresh_dir(c, "gw_kill");
    std::fflush(stdout);
    const pid_t parent = ::getpid();
    const pid_t pid = ::fork();
    if (pid < 0) throw std::runtime_error("act 4: fork failed");
    if (pid == 0) {
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        ::alarm(30);
        if (::getppid() != parent) ::_exit(0);
        try {
            gw::Server server(server_config(dir));
            gw::crowd::CrowdConfig cc;
            cc.port = server.start();
            cc.clients = 4, cc.orders = 2'000'000, cc.n_symbols = 1, cc.session = patient();
            (void)gw::crowd::run_crowd(cc);
        } catch (...) {
            ::_exit(3);
        }
        ::_exit(4);  // not expected: the parent kills us long before the crowd finishes
    }
    ::usleep(static_cast<useconds_t>(c.quick ? 300'000 : 1'000'000));
    ::kill(pid, SIGKILL);
    int status = 0;
    ::waitpid(pid, &status, 0);
    const bool killed = WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    const auto rep = journal::recover(dir);
    const auto rc = replay_check(dir, 2);
    std::printf("kill -9 mid-run: child killed by SIGKILL: %s; recovered %llu records (torn tail %d, CRC error %d); replayed "
                "twice and from 2 snapshots: %s, hash %016llx\n",
                killed ? "yes" : "NO", static_cast<unsigned long long>(rep.records), rep.had_torn_tail, rep.had_crc_error,
                rc.ok ? "identical" : "DIFFERENT", static_cast<unsigned long long>(rc.hash));
    csv.row({std::string("kill9_recovered_records"), static_cast<std::int64_t>(rep.records), std::string(rc.ok ? "identical" : "different")});
    std::filesystem::remove_all(dir);
    return killed && rc.ok && rep.records > 0 && !rep.had_crc_error;
}

// Deterministic variant for the determinism matrix: one client in lock step, so the arrival order is fixed.
std::uint64_t lockstep_session(const Ctx& c, bool& ok) {
    const std::string dir = fresh_dir(c, "gw_lock");
    std::uint64_t live_hash = 0;
    {
        gw::Server server(server_config(dir));
        wire::WireClient client(server.start(), 1, patient());
        if (!client.connect()) throw std::runtime_error("act 4: logon failed");
        auto rng = core::make_stream(3, 0, core::RngPurpose::Crowd);
        const std::int64_t n = c.size(5000, 1000, 400);
        for (std::int64_t i = 0; i < n; ++i) {
            gw::NewOrderMsg m;
            m.sym = 1, m.side = rng.uniform_int(0, 1) ? Side::Sell : Side::Buy;
            m.px = 100 + rng.uniform_int(-4, 4), m.qty = rng.uniform_int(1, 9);
            client.send_new(m);
            const std::uint64_t want = client.ledger.acks + client.ledger.rejects + 1;
            while (client.ledger.acks + client.ledger.rejects < want)
                if (!client.poll(std::chrono::milliseconds(2))) throw std::runtime_error("act 4: connection lost");
        }
        std::atomic<int> done{0};
        client.finish(done, 1);
        server.stop();
        live_hash = server.engine_state_hash();
        ok &= client.ledger.missing == 0 && client.ledger.bad_replies == 0;
    }
    const auto rc = replay_check(dir, 3);
    ok &= rc.ok && rc.hash == live_hash;
    std::filesystem::remove_all(dir);
    return live_hash;
}

bool live_session(const Ctx& c, qc::CsvWriter& h4, qc::CsvWriter& h5) {
    const std::string dir = fresh_dir(c, "gw_live");
    const int n_zi = 16;
    const auto how_long = std::chrono::seconds(c.quick ? 8 : 60);
    gw::Server server(server_config(dir));
    const std::uint16_t port = server.start();
    mm::MmConfig mc;
    mc.model = mm::MmConfig::Model::AvellanedaStoikov, mc.gamma = 0.1, mc.k = 0.6, mc.A = 0.18, mc.max_inv = 10;
    mm::MmStrategy mm_strategy(mc, 1);
    wire::WireStrategy maker(port, 100, patient(), mm_strategy);
    std::vector<std::unique_ptr<wire::WireZi>> zi;
    if (!maker.connect()) throw std::runtime_error("act 4: logon failed");
    for (int i = 0; i < n_zi; ++i) {
        zi.push_back(std::make_unique<wire::WireZi>(port, static_cast<OwnerId>(i + 1), patient(), 41, 1.0));
        if (!zi.back()->connect()) throw std::runtime_error("act 4: logon failed");
    }
    std::atomic<int> done{0};
    {
        std::vector<std::jthread> threads;
        threads.emplace_back([&] { maker.run_for(how_long), maker.finish(done, n_zi + 1); });
        for (auto& z : zi) threads.emplace_back([&, p = z.get()] { p->run_for(how_long), p->finish(done, n_zi + 1); });
    }
    server.stop();
    const std::uint64_t live_hash = server.engine_state_hash();

    std::vector<const wire::WireClient*> all{&maker};
    for (const auto& z : zi) all.push_back(z.get());
    const auto view = gw::crowd::replay_journal(dir);
    std::uint64_t sent = 0, acks = 0, rejects = 0, bad = 0, missing = 0, fill_mismatch = 0, unfinished = 0;
    std::vector<double> rtt;
    for (const auto* cl : all) {
        const auto& l = cl->ledger;
        sent += l.sent, acks += l.acks, rejects += l.rejects, bad += l.bad_replies, missing += l.missing;
        unfinished += l.finished ? 0 : 1;
        const auto it = view.trades.find(l.owner);
        fill_mismatch += !(l.trades == (it == view.trades.end() ? gw::crowd::FillTotals{} : it->second));
        rtt.insert(rtt.end(), l.rtt_us.begin(), l.rtt_us.end());
    }
    const auto rc = replay_check(dir, 5);
    const bool ledgers_ok = missing == 0 && bad == 0 && fill_mismatch == 0 && unfinished == 0 &&
                            view.new_accepted == acks && view.new_rejected == rejects;
    std::printf("live session %lld s: %d ZI clients + 1 AS market maker over TCP on 127.0.0.1; %llu commands journaled\n",
                static_cast<long long>(how_long.count()), n_zi, static_cast<unsigned long long>(server.commands()));
    std::printf("  new orders %llu: acks %llu, rejects %llu, missing %llu, duplicate %llu; owners whose fills differ from the "
                "journal: %llu\n", static_cast<unsigned long long>(sent), static_cast<unsigned long long>(acks),
                static_cast<unsigned long long>(rejects), static_cast<unsigned long long>(missing),
                static_cast<unsigned long long>(bad), static_cast<unsigned long long>(fill_mismatch));
    std::printf("  maker: fills %lld, max |position| %lld (bound %d), mark-to-mid PnL %.1f tick-lots (printed, never asserted)\n",
                static_cast<long long>(mm_strategy.stats().fills), static_cast<long long>(maker.max_abs_position()), mc.max_inv,
                maker.pnl());
    std::printf("  live engine hash %016llx; replayed twice + 5 snapshot+tail: %016llx (%s), %.2f M records/s\n",
                static_cast<unsigned long long>(live_hash), static_cast<unsigned long long>(rc.hash),
                rc.ok && rc.hash == live_hash ? "identical" : "DIFFERENT", rc.records_per_s * 1e-6);
    std::vector<double> sorted = rtt;
    std::sort(sorted.begin(), sorted.end());
    std::printf("  order -> ack RTT histogram (us, %zu orders):\n", sorted.size());
    double lo = 0.0;
    for (double hi : {25.0, 50.0, 100.0, 200.0, 400.0, 800.0, 1600.0, 3200.0, 1e12}) {
        const auto n = std::lower_bound(sorted.begin(), sorted.end(), hi) - std::lower_bound(sorted.begin(), sorted.end(), lo);
        std::printf("    %6.0f - %-8.3g %8td %s\n", lo, hi, n,
                    std::string(sorted.empty() ? 0 : static_cast<std::size_t>(50 * n) / sorted.size(), '#').c_str());
        lo = hi;
    }
    const double p50 = quantile(rtt, 0.5), p99 = quantile(rtt, 0.99);
    std::printf("  p50 %.1f us, p99 %.1f us (paced live load, not saturation)\n", p50, p99);
    const std::string tag = machine_tag();
    h5.row({std::string("live_16zi_1mm_paced"), static_cast<std::int64_t>(n_zi + 1), p50, p99,
            static_cast<double>(acks + rejects) / static_cast<double>(how_long.count()),
            static_cast<std::int64_t>(acks + rejects), static_cast<std::int64_t>(missing + bad), tag});
    h4.row({std::string("live_commands"), static_cast<std::int64_t>(server.commands()), std::string(ledgers_ok ? "ledgers_reconcile" : "LEDGER_MISMATCH")});
    h4.row({std::string("live_replay_twice_and_5_snapshots"), static_cast<std::int64_t>(rc.records),
            std::string(rc.ok && rc.hash == live_hash ? "identical" : "different")});
    h4.row({std::string("live_replay_records_per_s"), static_cast<std::int64_t>(rc.records_per_s), tag});
    std::filesystem::remove_all(dir);
    const bool bounded = maker.max_abs_position() <= mc.max_inv;
    return ledgers_ok && rc.ok && rc.hash == live_hash && bounded && !server.failed();
}

// One order at a time through the full path (parse, session, ring, journal append, match, ring, send), journal on.
// The journal is a mapped file: no fsync per message (msync(MS_ASYNC) only when the server stops).
bool ping(const Ctx& c, qc::CsvWriter& h5) {
    const std::string dir = fresh_dir(c, "gw_ping");
    gw::ServerConfig sc = server_config(dir);
    sc.market_data = false;
    gw::Server server(sc);
    gw::Client client("127.0.0.1", server.start(), 1, "ping", sc.session);
    if (!client.connect_and_logon(std::chrono::seconds(10))) throw std::runtime_error("act 4: logon failed");
    const int pings = c.quick ? 1000 : 10'000, warm = 200;
    std::vector<double> rtt;
    std::uint64_t lost = 0;
    for (int i = 0; i < pings + warm; ++i) {
        gw::NewOrderMsg m;
        m.cl_id = static_cast<ClientOrderId>(i + 1), m.sym = 1, m.side = Side::Buy, m.px = 50, m.qty = 1;
        const std::uint64_t t0 = qc::now_ns();
        client.send_new(m);
        OrderId id = 0;
        while (id == 0)
            if (client.poll(std::chrono::seconds(5), [&](gw::MsgType t, std::span<const std::byte> p) {
                    gw::AckMsg a;
                    if (t == gw::MsgType::Ack && gw::decode(p, a) && a.cl_id == m.cl_id) id = a.order_id;
                }) <= 0)
                break;
        if (id == 0) {
            ++lost;
            break;
        }
        if (i >= warm) rtt.push_back(static_cast<double>(qc::now_ns() - t0) * 1e-3);
        client.send_cancel(m.cl_id + (1ULL << 32), id, SymbolId{1});
        bool done = false;
        while (!done)
            if (client.poll(std::chrono::seconds(5), [&](gw::MsgType t, std::span<const std::byte>) {
                    done |= t == gw::MsgType::CancelAck;
                }) <= 0)
                break;
    }
    client.close();
    server.stop();
    const double p50 = quantile(rtt, 0.5), p99 = quantile(rtt, 0.99);
    std::printf("single-order ping, journal on (no fsync per message): %zu pings, RTT p50 %.1f us, p99 %.1f us\n", rtt.size(), p50,
                p99);
    h5.row({std::string("ping_journal_on"), std::int64_t{1}, p50, p99, 0.0, static_cast<std::int64_t>(rtt.size()),
            static_cast<std::int64_t>(lost), machine_tag()});
    std::filesystem::remove_all(dir);
    return lost == 0;
}

bool flood(const Ctx& c, qc::CsvWriter& h5) {
    const std::string dir = fresh_dir(c, "gw_flood");
    gw::ServerConfig sc = server_config(dir);
    sc.market_data = false;
    sc.journal_segment_bytes = 64ull << 20;
    gw::Server server(sc);
    gw::crowd::CrowdConfig cc;
    cc.port = server.start();
    cc.clients = 16, cc.orders = c.quick ? 2'000 : 20'000, cc.n_symbols = 1, cc.session = patient();
    const std::uint64_t t0 = qc::now_ns();
    const auto ledgers = gw::crowd::run_crowd(cc);
    const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
    server.stop();
    std::uint64_t replies = 0, lost = 0;
    std::vector<double> rtt;
    for (const auto& l : ledgers) {
        replies += l.acks + l.rejects, lost += l.missing + l.bad_replies + (l.finished ? 0 : 1);
        rtt.insert(rtt.end(), l.rtt_us.begin(), l.rtt_us.end());
    }
    const double p50 = quantile(rtt, 0.5), p99 = quantile(rtt, 0.99);
    std::printf("flood, 16 clients x %d orders (window 64, journal on, no market data): %.0f order replies/s, %llu commands/s, "
                "RTT p50 %.0f us p99 %.0f us (queueing at saturation), lost or duplicated %llu\n", cc.orders,
                static_cast<double>(replies) / secs, static_cast<unsigned long long>(static_cast<double>(server.commands()) / secs),
                p50, p99, static_cast<unsigned long long>(lost));
    h5.row({std::string("flood_16_clients_window64"), std::int64_t{16}, p50, p99, static_cast<double>(replies) / secs,
            static_cast<std::int64_t>(replies), static_cast<std::int64_t>(lost), machine_tag()});
    std::filesystem::remove_all(dir);
    return lost == 0;
}
}  // namespace

ActResult act_gateway(const Ctx& c) {
    banner("act 4: gateway");
    ActResult out;
    core::StateHasher h;
    if (c.mini) {
        h.u64(lockstep_session(c, out.ok));
        out.digest = h.digest();
        return out;
    }
    qc::CsvWriter h4(out_path(c, "h4_replay.csv"), {"check", "count", "result"});
    out.ok &= kill_nine(c, h4);  // first: fork needs a single-threaded process
    qc::CsvWriter h5(out_path(c, "h5_gateway_rtt.csv"),
                     {"phase", "clients", "rtt_p50_us", "rtt_p99_us", "replies_per_s", "replies", "lost_or_duplicated", "machine"});
    out.ok &= live_session(c, h4, h5);
    out.ok &= ping(c, h5);
    out.ok &= flood(c, h5);
    h.u64(lockstep_session(c, out.ok));
    out.digest = h.digest();  // only the lock-step part is deterministic: live arrival order is not
    return out;
}

}  // namespace meridian::demo
