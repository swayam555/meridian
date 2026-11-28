// 16 clients x 50 000 orders (4 x 2000 under tsan): no lost or duplicated replies or fills, replay equals live.
#include <qc/test.hpp>

#include <cstdio>

#include "../apps/crowd.hpp"
#include "meridian/gateway/server.hpp"

using namespace meridian;
using namespace meridian::gateway;

#ifdef MERIDIAN_TSAN
constexpr int kClients = 4, kOrders = 2000;
#else
constexpr int kClients = 16, kOrders = 50'000;
#endif

TEST_CASE("stress: every order gets exactly one reply and fills reconcile with the journal") {
    const crowd::ScratchDir dir("stress");
    ServerConfig sc;
    sc.journal_dir = dir.path;
    sc.symbols = crowd::symbols(2);
    sc.session.timeout_ns = 60'000'000'000;
    Server server(sc);
    crowd::CrowdConfig cc;
    cc.port = server.start();
    cc.clients = kClients;
    cc.orders = kOrders;
    cc.session = sc.session;
    cc.seed = 9;
    const std::uint64_t t0 = qc::now_ns();
    const auto ledgers = crowd::run_crowd(cc);
    const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
    server.stop();
    CHECK_FALSE(server.failed());

    const auto view = crowd::replay_journal(dir.path);
    std::uint64_t acks = 0, rejects = 0, requests = 0;
    Qty buy = 0, sell = 0;
    for (const auto& l : ledgers) {
        CAPTURE(l.owner);
        CHECK(l.finished);
        CHECK(l.sent == static_cast<std::uint64_t>(kOrders));
        CHECK(l.missing == 0);
        CHECK(l.bad_replies == 0);
        CHECK(l.responses == l.requests);
        CHECK(l.session_rejects == 0);
        const auto it = view.trades.find(l.owner);
        REQUIRE(it != view.trades.end());
        CHECK(l.trades == it->second);
        acks += l.acks, rejects += l.rejects, requests += l.requests;
        buy += l.trades.buy, sell += l.trades.sell;
    }
    CHECK(acks + rejects == static_cast<std::uint64_t>(kClients) * kOrders);
    CHECK(view.new_accepted == acks);
    CHECK(view.commands == acks + rejects + requests);
    CHECK(buy == sell);
    CHECK(view.hash == server.engine_state_hash());
    std::printf("stress: %llu commands in %.2f s (%.0f/s), %llu frames out\n", (unsigned long long)view.commands, secs,
                static_cast<double>(view.commands) / secs, (unsigned long long)server.stats().frames_out);
}
