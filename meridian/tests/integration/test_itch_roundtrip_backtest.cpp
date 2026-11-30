// I-3: latent-crowd market (seed 7, 30 simulated minutes) -> ItchPublisher -> .itch file -> ReplayVenue with a passive
// market maker and the L3Fifo queue model. The rebuilt book equals the engine at every publish point, the replay is
// deterministic, and every maker fill is backed by an execution at or through its price at that timestamp.
#include <unistd.h>

#include <map>
#include <memory>
#include <unordered_map>

#include "itest.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/replay_venue.hpp"
#include "meridian/feed/itch_codec.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/l3_book.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/mm/mm_strategy.hpp"

using namespace meridian;
namespace bt = meridian::backtest;

namespace {
constexpr Ts kSec = 1'000'000'000;
constexpr Ts kHorizon = 1800 * kSec;

// Publishes to a file and to a live L3 builder, and compares depth after every command.
struct Tap final : flow::CommandBoundarySink {
    const exchange::Engine& eng;
    feed::ItchFileWriter file;
    feed::L3BookBuilder book;
    feed::ItchPublisher pub;
    std::uint64_t checks = 0, mismatches = 0;
    Tap(const std::string& path, const exchange::Engine& e, const exchange::SymbolSpec& s)
        : eng(e), file(path), pub({s}, [this](std::span<const std::byte> m) {
              file.write(m);
              (void)feed::decode_one(m, book);
          }) {}
    void on_event(const exchange::Event& e) override { pub.on_event(e); }
    void on_command_end(Ts) override {
        pub.end_of_command();
        ++checks;
        for (const Side sd : {Side::Buy, Side::Sell}) {
            exchange::Level a[128], b[128];
            const int na = eng.book(1).depth(sd, a), nb = book.depth(2, sd, b);
            bool same = na == nb;
            for (int i = 0; same && i < na; ++i)
                same = a[i].px * 100 == b[i].px && a[i].qty == b[i].qty && a[i].orders == b[i].orders;
            mismatches += !same;
        }
    }
};

// Executions of the file by timestamp: the lowest bid-side and the highest ask-side execution price (in ticks).
struct Executions final : feed::Handler {
    struct Ref {
        Px px;
        bool buy;
    };
    std::unordered_map<std::uint64_t, Ref> refs;
    std::map<Ts, Px> low_bid, high_ask;
    void on_add(const feed::AddOrder& m) override { refs[m.ref] = {static_cast<Px>(m.px4) / 100, m.side == 'B'}; }
    void on_replace(const feed::OrderReplace& m) override {
        const auto it = refs.find(m.orig_ref);
        if (it != refs.end()) refs[m.new_ref] = {static_cast<Px>(m.px4) / 100, it->second.buy};
    }
    void on_executed(const feed::OrderExecuted& m) override {
        const auto it = refs.find(m.ref);
        if (it == refs.end()) return;
        const Ts ts = static_cast<Ts>(m.h.ts_ns);
        auto& side = it->second.buy ? low_bid : high_ask;
        const auto [at, fresh] = side.emplace(ts, it->second.px);
        if (!fresh) at->second = it->second.buy ? std::min(at->second, it->second.px) : std::max(at->second, it->second.px);
    }
};

bt::BacktestResult replay(const std::string& path) {
    mm::MmConfig mc;
    mc.model = mm::MmConfig::Model::Symmetric, mc.gamma = 0.1, mc.k = 0.6, mc.A = 0.18, mc.max_inv = 10;
    mm::MmStrategy strat(mc, 1);
    bt::RunConfig rc;
    rc.seed = 7, rc.start = 300 * kSec, rc.end = kHorizon;
    const auto lat = bt::lognormal_latency(200'000, 0.3, 300'000, 0.3, 100'000);
    return bt::run_replay(rc, path, 2, strat, *lat, {bt::QueueModelKind::L3Fifo, 2.0});
}
}  // namespace

TEST_CASE("I-3: ITCH round trip and replay backtest") {
    const itest::Scratch dir("i3");
    const std::string path = dir.path + "/market.itch";
    std::uint64_t book_hash = 0;
    {
        exchange::Engine eng({1u << 16});
        flow::SimConfig sc;
        sc.seed = 7, sc.horizon = kHorizon, sc.sym = flow::sim_symbol(1);
        flow::MarketSim sim(sc, eng);
        sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
        sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
        Tap tap(path, eng, sc.sym);
        sim.add_sink(&tap);
        sim.run_until(kHorizon);
        tap.file.flush();
        CHECK(tap.checks > 1000);
        CHECK(tap.mismatches == 0);
        CHECK(tap.book.unknown_refs() == 0);
        CHECK(tap.book.anomalies() == 0);
        book_hash = tap.book.state_hash();
    }
    const auto a = replay(path), b = replay(path);
    CHECK(a.hash == b.hash);
    REQUIRE_FALSE(a.fills.empty());

    Executions ex;
    feed::ItchFileReader reader(path);
    std::span<const std::byte> msg;
    while (reader.next(msg)) (void)feed::decode_one(msg, ex);
    std::size_t unbacked = 0, taker = 0;
    for (const auto& f : a.fills) {
        if (!f.maker) {
            ++taker;
            continue;
        }
        const auto& side = f.side == Side::Buy ? ex.low_bid : ex.high_ask;
        const auto it = side.find(f.ts);
        const bool ok = it != side.end() && (f.side == Side::Buy ? it->second <= f.px : it->second >= f.px);
        unbacked += !ok;
    }
    CHECK(unbacked == 0);
    CHECK(taker == 0);  // quotes are post-only
    std::printf("I-3: %zu replay fills, %zu without an execution at or through their price\n", a.fills.size(), unbacked);
    itest::write_digests("I-3", {{"book_hash", book_hash}, {"replay_hash", a.hash}});
}
