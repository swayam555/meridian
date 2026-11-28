// D-16 and the WORKPLAN row: the same strategy on the simulated market and on its recorded ITCH feed.
//  (a) a strategy that never trades: zero fills in both worlds and the same sequence of books;
//  (b) one tiny order queued at the touch: with L3Fifo every replay fill is also a sim fill (same time, price, qty).
#include <qc/test.hpp>

#include <set>
#include <tuple>

#include "bt_util.hpp"
#include "meridian/testing/soft.hpp"

using namespace bttest;

namespace {
constexpr Ts kHorizon = 90 * kSec;

struct BookLog {
    std::vector<std::tuple<Ts, Px, Px, Qty, Qty>> v;  // (now, bid, ask, bid qty, ask qty)
};

// Observes only; never sends.
struct Watcher final : bt::Strategy {
    BookLog log;
    std::string name() const override { return "watcher"; }
    void on_book(const ex::BookView& b, bt::OrderSink& o) override {
        const Px bid = b.best_bid(), ask = b.best_ask();
        log.v.emplace_back(o.now(), bid, ask, bid == kNoPx ? 0 : b.bid_qty_at(bid), ask == kNoPx ? 0 : b.ask_qty_at(ask));
    }
};

// One buy of 1 lot at (best bid - back_ticks), placed from the book it last saw when its timer fires.
struct OneShot final : bt::Strategy {
    Ts at;
    Px back_ticks;
    Side side;
    Px bid = kNoPx, ask = kNoPx;
    std::vector<bt::FillReport> fills;
    OneShot(Ts t, Px back, Side s) : at(t), back_ticks(back), side(s) {}
    std::string name() const override { return "oneshot"; }
    void on_start(bt::OrderSink& o) override { o.set_timer(at, 1); }
    void on_book(const ex::BookView& b, bt::OrderSink&) override { bid = b.best_bid(), ask = b.best_ask(); }
    void on_timer(std::uint64_t, bt::OrderSink& o) override {
        if (bid == kNoPx || ask == kNoPx) return;
        o.send(side == Side::Buy ? limit(Side::Buy, bid - back_ticks, 1) : limit(Side::Sell, ask + back_ticks, 1));
    }
    void on_fill(const bt::FillReport& f, bt::OrderSink&) override { fills.push_back(f); }
};

bt::RunConfig config(std::uint64_t seed) {
    bt::RunConfig c;
    c.seed = seed, c.start = 20 * kSec, c.end = kHorizon;
    return c;
}
}  // namespace

TEST_CASE("D-16 (a): a strategy that never trades sees the same books and has zero fills in sim and replay") {
    for (std::uint64_t seed : {1, 2, 3}) {
        const std::string path = "bt_svr_a_" + std::to_string(seed) + ".itch";
        record_itch(path, seed, kHorizon);
        auto lat = bt::constant_latency(100'000, 50'000, 50'000);

        Market m(seed, kHorizon);
        Watcher ws;
        const auto rs = bt::run_sim(config(seed), m.sim, m.eng, 1, ws, *lat);
        Watcher wr;
        const auto rr = bt::run_replay(config(seed), path, 2, wr, *lat, {bt::QueueModelKind::L3Fifo, 2.0});

        CHECK(rs.fills.empty());
        CHECK(rr.fills.empty());
        CHECK(rs.orders_sent == 0);
        CHECK(rr.orders_sent == 0);
        CHECK(rs.equity.size() == rr.equity.size());
        REQUIRE(!ws.log.v.empty());
        // Both deliver the book after every change. The replay groups commands that share a timestamp, so its list
        // is a subsequence of the sim's: every replay observation equals one sim observation with the same time.
        std::set<std::tuple<Ts, Px, Px, Qty, Qty>> sim_obs(ws.log.v.begin(), ws.log.v.end());
        std::int64_t missing = 0;
        for (const auto& o : wr.log.v) missing += sim_obs.count(o) == 0;
        CHECK(missing == 0);
        CHECK(wr.log.v.size() <= ws.log.v.size());
        CHECK(wr.log.v.size() > 100);
        // the last book either venue delivered is the same market state
        CHECK(std::get<1>(wr.log.v.back()) == std::get<1>(ws.log.v.back()));
        CHECK(std::get<2>(wr.log.v.back()) == std::get<2>(ws.log.v.back()));
        // mid-marked equity of a flat strategy is exactly zero everywhere
        for (const auto& [t, e] : rr.equity) CHECK(e == 0.0);
    }
}

// back_ticks = 0 joins the touch: when the touch level empties around our order, our order becomes the best price in
// the sim and changes how the ZI agents price (the sim has impact, the replay has none), so exact agreement is only
// expected away from the touch. back_ticks = 2 is the hard property; back_ticks = 0 is reported (soft).
TEST_CASE("sim vs replay (L3Fifo): replay fills of a tiny passive order are a subset of the sim's fills") {
    for (Px back : {Px{2}, Px{0}}) {
        std::int64_t sim_fills = 0, replay_fills = 0, runs = 0, equal_runs = 0, subset_runs = 0;
        for (std::uint64_t seed : {1, 2, 3, 4}) {
            const std::string path = "bt_svr_b_" + std::to_string(seed) + ".itch";
            record_itch(path, seed, kHorizon);
            for (Ts t0 : {30 * kSec + 123'456'789, 45 * kSec + 987'654'321, 60 * kSec + 555'555'555}) {
                for (Side side : {Side::Buy, Side::Sell}) {
                    auto lat = bt::constant_latency(100'000, 50'000, 50'000);
                    Market m(seed, kHorizon);
                    OneShot os(t0, back, side);
                    const auto rs = bt::run_sim(config(seed), m.sim, m.eng, 1, os, *lat);
                    OneShot orr(t0, back, side);
                    const auto rr = bt::run_replay(config(seed), path, 2, orr, *lat, {bt::QueueModelKind::L3Fifo, 2.0});
                    ++runs;
                    sim_fills += static_cast<std::int64_t>(rs.fills.size());
                    replay_fills += static_cast<std::int64_t>(rr.fills.size());
                    std::set<std::tuple<Ts, Px, Qty, int>> sf;
                    for (const auto& f : rs.fills) sf.emplace(f.ts, f.px, f.qty, static_cast<int>(f.side));
                    bool subset = true;
                    for (const auto& f : rr.fills) subset = subset && sf.count({f.ts, f.px, f.qty, static_cast<int>(f.side)}) == 1;
                    if (back > 0) {
                        INFO("seed=" << seed << " t0=" << t0 << " side=" << static_cast<int>(side));
                        CHECK(subset);
                    }
                    subset_runs += subset;
                    equal_runs += rs.fills.size() == rr.fills.size();
                }
            }
        }
        std::printf("sim vs replay back=%lld: %lld runs, sim fills %lld, replay fills %lld, equal counts %lld, subset %lld\n",
                    static_cast<long long>(back), static_cast<long long>(runs), static_cast<long long>(sim_fills),
                    static_cast<long long>(replay_fills), static_cast<long long>(equal_runs), static_cast<long long>(subset_runs));
        CHECK(runs == 24);
        if (back > 0) CHECK(sim_fills > 0);  // the property is not vacuous
        else meridian::testing::soft_true("soft_sim_replay_touch_subset", subset_runs == runs, "touch orders can move the sim market");
    }
}
