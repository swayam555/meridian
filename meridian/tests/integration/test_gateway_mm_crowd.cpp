// I-2: gateway::Server on an ephemeral 127.0.0.1 port, a crowd of ZiAgent policies over TCP and one Avellaneda-Stoikov
// market maker driven through the OrderSink adapter. Every order gets exactly one Ack or Reject, fills reconcile per
// owner with the journal, the maker stays within +-max_inv, and the journal replays to the live engine hash twice.
#include <unistd.h>

#include <atomic>
#include <memory>
#include <thread>

#include "gateway_drivers.hpp"
#include "itest.hpp"
#include "meridian/gateway/server.hpp"
#include "meridian/mm/mm_strategy.hpp"

using namespace meridian;
using namespace std::chrono_literals;
namespace gw = meridian::gateway;

TEST_CASE("I-2: crowd plus market maker over TCP: ledgers reconcile and the journal replays") {
#ifdef MERIDIAN_TSAN
    constexpr int kZi = 4;
    constexpr auto kRun = 3s;
#else
    constexpr int kZi = 8;
    constexpr auto kRun = 20s;
#endif
    const itest::Scratch dir("i2");
    gw::ServerConfig sc;
    sc.journal_dir = dir.path + "/wal";
    sc.symbols = gw::crowd::symbols(1);
    sc.session.timeout_ns = 60'000'000'000;
    sc.max_orders = 1u << 16;
    sc.journal_segment_bytes = 4 << 20;
    gw::Server server(sc);
    const std::uint16_t port = server.start();

    mm::MmConfig mc;
    mc.model = mm::MmConfig::Model::AvellanedaStoikov, mc.gamma = 0.1, mc.k = 0.6, mc.A = 0.18, mc.max_inv = 10;
    mm::MmStrategy strategy(mc, 1);
    wire::WireStrategy maker(port, 100, sc.session, strategy);
    REQUIRE(maker.connect());
    std::vector<std::unique_ptr<wire::WireZi>> zi;
    for (int i = 0; i < kZi; ++i) {
        zi.push_back(std::make_unique<wire::WireZi>(port, static_cast<OwnerId>(i + 1), sc.session, 41, 4.0));
        REQUIRE(zi.back()->connect());
    }
    std::atomic<int> done{0};
    {
        std::vector<std::jthread> threads;
        threads.emplace_back([&] { maker.run_for(kRun), maker.finish(done, kZi + 1); });
        for (auto& z : zi) threads.emplace_back([&, p = z.get()] { p->run_for(kRun), p->finish(done, kZi + 1); });
    }
    server.stop();
    CHECK_FALSE(server.failed());

    const auto view = gw::crowd::replay_journal(sc.journal_dir, sc.max_orders);
    std::uint64_t acks = 0, rejects = 0, fills = 0;
    std::vector<const wire::WireClient*> all{&maker};
    for (const auto& z : zi) all.push_back(z.get());
    for (const auto* c : all) {
        const auto& l = c->ledger;
        CHECK(l.finished);
        CHECK(l.missing == 0);
        CHECK(l.bad_replies == 0);
        CHECK(l.session_rejects == 0);
        CHECK(l.acks + l.rejects == l.sent);
        const auto it = view.trades.find(l.owner);
        const gw::crowd::FillTotals want = it == view.trades.end() ? gw::crowd::FillTotals{} : it->second;
        CHECK(l.trades == want);
        acks += l.acks, rejects += l.rejects, fills += l.trades.fills;
    }
    CHECK(view.new_accepted == acks);
    CHECK(view.new_rejected == rejects);
    CHECK(maker.max_abs_position() <= mc.max_inv);
    CHECK(view.hash == server.engine_state_hash());
    CHECK(gw::crowd::replay_journal(sc.journal_dir, sc.max_orders).hash == view.hash);
    CHECK(fills > 0);
    CHECK(maker.ledger.sent > 0);
    std::printf("I-2: %llu commands, %llu acks, %llu rejects, maker sent %llu filled %lld max|q| %lld, PnL %.1f (not asserted)\n",
                static_cast<unsigned long long>(server.commands()), static_cast<unsigned long long>(acks),
                static_cast<unsigned long long>(rejects), static_cast<unsigned long long>(maker.ledger.sent),
                static_cast<long long>(strategy.stats().fills), static_cast<long long>(maker.max_abs_position()), maker.pnl());
    itest::write_digests("I-2", {{"engine_state_hash", view.hash}});
}
