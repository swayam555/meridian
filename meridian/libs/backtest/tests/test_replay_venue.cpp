// ReplayVenue on scripted ITCH: queue positions under each model, fills, taker walks, reject paths, determinism.
// All message times are far below 1 s; latencies are 1 us so a callback at T sees the market through T - 1 us.
#include <qc/test.hpp>

#include "bt_util.hpp"

using namespace bttest;

namespace {
constexpr std::uint32_t kP = 10'000;  // 100 ticks at tick_px4 = 100
constexpr Ts kUs = 1'000;

bt::RunConfig cfg(Ts start, Ts end) {
    bt::RunConfig c;
    c.seed = 5, c.start = start, c.end = end, c.equity_sample_ns = 5 * kUs;
    return c;
}

// Queue scenario. Level 100@100 (ref1 60, ref2 40), our buy 10@100 arrives at 1 us, ref3 (100) joins behind us.
std::string write_queue_script(const std::string& path) {
    Script s(path);
    s.add(100, 1, 'B', 60, kP);
    s.add(101, 2, 'B', 40, kP);
    s.add(2'000, 3, 'B', 100, kP);
    s.cancel(3'000, 1, 50);   // ahead of us
    s.exec(4'000, 2, 30);     // ahead of us
    s.exec(5'000, 1, 10);     // ahead (ref1 is now empty and gone)
    s.exec(6'000, 2, 10);     // ahead (ref2 is now empty)
    s.exec(7'000, 3, 5);      // behind us: it can only trade after we did
    s.exec(8'000, 3, 20);
    s.flush();
    return path;
}

struct QueueRun {
    std::vector<std::int64_t> fronts;  // at 2.5, 3.5, ... 6.5 us
    bt::BacktestResult res;
};

QueueRun run_queue(bt::QueueModelKind kind, const std::string& path) {
    auto lat = bt::constant_latency(1 * kUs, 1 * kUs, 1 * kUs);
    Scripted s;
    ClientOrderId cl = 0;
    std::unique_ptr<bt::ReplayVenue> venue;
    QueueRun out;
    s.start = [&](bt::OrderSink& o) {
        cl = o.send(limit(Side::Buy, 100, 10));
        for (Ts t : {2'500, 3'500, 4'500, 5'500, 6'500}) o.set_timer(t, static_cast<std::uint64_t>(t));
    };
    s.timer = [&](std::uint64_t, bt::OrderSink&) { out.fronts.push_back(venue->queue_front(cl)); };
    venue = std::make_unique<bt::ReplayVenue>(cfg(0, 20 * kUs), 2, s, *lat, bt::QueueModelConfig{kind, 2.0});
    out.res = venue->run(path);
    return out;
}
}  // namespace

TEST_CASE("queue position under RiskAverse / Prob(2) / L3Fifo follows the script exactly") {
    const std::string path = write_queue_script("bt_queue_script.itch");
    // Level qty before the cancel is 200 (100 ahead + 100 behind us), so back = 100 and p = 0.5 at the first
    // decrease. Prob(2): 100 -> cancel 50 -> 75 (p = .5, reduction 25); every later change is a trade (front -= q).
    const QueueRun ra = run_queue(bt::QueueModelKind::RiskAverse, path);
    REQUIRE(ra.fronts.size() == 5);
    CHECK(ra.fronts == std::vector<std::int64_t>{100, 100, 70, 60, 50});  // cancel 50 -> 100; trade 30 -> 70
    CHECK(ra.res.fills.empty());  // 45 left ahead of us when the script ends: no fill under the conservative model

    const QueueRun pr = run_queue(bt::QueueModelKind::ProbPower, path);
    REQUIRE(pr.fronts.size() == 5);
    CHECK(pr.fronts == std::vector<std::int64_t>{100, 75, 45, 35, 25});
    CHECK(pr.res.fills.empty());

    const QueueRun l3 = run_queue(bt::QueueModelKind::L3Fifo, path);
    REQUIRE(l3.fronts.size() == 5);
    CHECK(l3.fronts == std::vector<std::int64_t>{100, 50, 20, 10, 0});  // exact: 100-50, -30, -10, -10
    REQUIRE(l3.res.fills.size() == 2);
    // front 0 -> ref3 executes 5: we are served 5 first, then ref3 executes 20: our last 5.
    CHECK(l3.res.fills[0].ts == 7'000);
    CHECK(l3.res.fills[0].qty == 5);
    CHECK(l3.res.fills[0].px == 100);
    CHECK(l3.res.fills[0].maker);
    CHECK(!l3.res.fills[0].order_done);
    CHECK(l3.res.fills[1].ts == 8'000);
    CHECK(l3.res.fills[1].qty == 5);
    CHECK(l3.res.fills[1].order_done);
    CHECK(l3.res.max_abs_position == 10);
    // cash: bought 10 @ 100
    CHECK(l3.res.equity.back().second == doctest::Approx(-1000.0 + 10.0 * 100.0).epsilon(1e-12));  // mid is 0.5*(bid+ask); ask empty -> bid 100
}

namespace {
void write_twin_script(const std::string& path, bool twin) {
    Script s(path);
    s.add(100, 1, 'B', 60, kP);
    s.add(101, 2, 'B', 40, kP);
    if (twin) s.add(1'000, 99, 'B', 10, kP);  // joins where our virtual order does (it arrives at 1 us)
    s.add(2'000, 3, 'B', 100, kP);
    s.cancel(3'000, 1, 50);
    s.exec(4'000, 2, 30);
    s.add(4'500, 4, 'B', 7, kP);
    s.cancel(4'600, 4, 3);
    s.replace(4'700, 2, 5, 10, kP);  // ref2 (10 left, ahead of us) is replaced: it loses its place
    s.exec(5'000, 1, 10);
    s.del(6'000, 3);
    s.flush();
}
}  // namespace

TEST_CASE("L3Fifo front equals the exact queue_ahead of a twin order in the builder") {
    // The oracle file holds a real twin order (ref 99); the venue runs on the same file WITHOUT it. The builder's
    // queue_ahead(twin) is the exact queue position our virtual order should have.
    write_twin_script("bt_queue_twin.itch", true);
    write_twin_script("bt_queue_notwin.itch", false);
    std::vector<std::pair<Ts, std::int64_t>> oracle;
    {
        feed::L3BookBuilder b;
        struct H final : feed::Handler {
            feed::L3BookBuilder* b;
            std::vector<std::pair<Ts, std::int64_t>>* out;
            void sample(Ts t) { out->emplace_back(t, b->queue_ahead(99)); }
            void on_add(const feed::AddOrder& m) override { b->on_add(m); sample(static_cast<Ts>(m.h.ts_ns)); }
            void on_executed(const feed::OrderExecuted& m) override { b->on_executed(m); sample(static_cast<Ts>(m.h.ts_ns)); }
            void on_cancel(const feed::OrderCancel& m) override { b->on_cancel(m); sample(static_cast<Ts>(m.h.ts_ns)); }
            void on_delete(const feed::OrderDelete& m) override { b->on_delete(m); sample(static_cast<Ts>(m.h.ts_ns)); }
            void on_replace(const feed::OrderReplace& m) override { b->on_replace(m); sample(static_cast<Ts>(m.h.ts_ns)); }
        } h;
        h.b = &b, h.out = &oracle;
        feed::ItchFileReader rd("bt_queue_twin.itch");
        std::span<const std::byte> msg;
        while (rd.next(msg)) feed::decode_one(msg, h);
    }
    auto at = [&](Ts t) {
        std::int64_t v = -2;
        for (const auto& [ts, q] : oracle)
            if (ts <= t) v = q;
        return v;
    };
    auto lat = bt::constant_latency(1 * kUs, 1 * kUs, 1 * kUs);
    Scripted s;
    ClientOrderId cl = 0;
    std::unique_ptr<bt::ReplayVenue> venue;
    std::vector<std::pair<Ts, std::int64_t>> got;
    const std::vector<Ts> times = {2'500, 3'500, 4'200, 4'550, 4'650, 4'750, 5'500, 6'500};
    s.start = [&](bt::OrderSink& o) {
        cl = o.send(limit(Side::Buy, 100, 10));
        for (Ts t : times) o.set_timer(t, static_cast<std::uint64_t>(t));
    };
    s.timer = [&](std::uint64_t t, bt::OrderSink&) { got.emplace_back(static_cast<Ts>(t), venue->queue_front(cl)); };
    venue = std::make_unique<bt::ReplayVenue>(cfg(0, 20 * kUs), 2, s, *lat,
                                              bt::QueueModelConfig{bt::QueueModelKind::L3Fifo, 2.0});
    venue->run("bt_queue_notwin.itch");
    REQUIRE(got.size() == times.size());
    for (const auto& [t, front] : got) {
        INFO("t=" << t);
        CHECK(front == at(t));
    }
    // hand check of the oracle: 100 -> -50 -> -30 = 20; ref2's last 10 replaced behind us -> 10; ref1's 10 executed -> 0
    CHECK(at(4'200) == 20);
    CHECK(at(4'750) == 10);
    CHECK(at(5'500) == 0);
}

TEST_CASE("taker orders walk the displayed book without moving it; IOC remainder cancels; FOK and post-only reject") {
    const std::string path = "bt_taker_script.itch";
    {
        Script s(path);
        s.add(100, 10, 'S', 5, 101 * 100);
        s.add(101, 11, 'S', 5, 102 * 100);
        s.add(102, 12, 'B', 8, 99 * 100);
        s.flush();
    }
    bt::RunConfig c = cfg(0, 50 * kUs);
    c.fees.taker_micro_per_lot = 30;
    c.fees.maker_micro_per_lot = -2;
    auto lat = bt::constant_latency(1 * kUs, 1 * kUs, 1 * kUs);
    Scripted s;
    std::vector<std::pair<ClientOrderId, ex::Reject>> rejects;
    int cancels = 0;
    ClientOrderId c_mkt = 0, c_ioc = 0;
    s.start = [&](bt::OrderSink& o) { o.set_timer(10 * kUs, 1); };
    s.timer = [&](std::uint64_t, bt::OrderSink& o) {
        c_mkt = o.send(market(Side::Buy, 8));                                            // 5 @ 101 + 3 @ 102
        c_ioc = o.send(limit(Side::Buy, 101, 10, 1, ex::Tif::Ioc));                       // 5 @ 101, 5 cancelled
        ex::NewOrder fok = limit(Side::Buy, 102, 20, 1, ex::Tif::Fok);                    // only 10 displayed
        o.send(fok);
        ex::NewOrder po = limit(Side::Buy, 101, 1);
        po.flags = ex::kPostOnly;
        o.send(po);                                                                       // would cross
        o.send(limit(Side::Buy, 100, 1, /*sym*/ 7));                                      // not our symbol
    };
    s.reject = [&](ClientOrderId cl, ex::Reject r, bt::OrderSink&) { rejects.emplace_back(cl, r); };
    s.cancelled = [&](ClientOrderId, bt::OrderSink&) { ++cancels; };
    bt::ReplayVenue v(c, 2, s, *lat, {bt::QueueModelKind::RiskAverse, 2.0});
    const auto r = v.run(path);
    // market buy 8: 5 @ 101 + 3 @ 102; IOC 10 @ 101: 5 @ 101 (the displayed ask is not consumed: no impact), 5 cancelled
    REQUIRE(r.fills.size() == 3);
    CHECK(r.fills[0].px == 101);
    CHECK(r.fills[0].qty == 5);
    CHECK(r.fills[1].px == 102);
    CHECK(r.fills[1].qty == 3);
    CHECK(r.fills[2].px == 101);
    CHECK(r.fills[2].qty == 5);
    for (const auto& f : r.fills) {
        CHECK(!f.maker);
        CHECK(f.fee == 30 * f.qty);
        CHECK(f.ts == 11 * kUs);  // sent at 10 us, entry 1 us
    }
    CHECK(r.fills[0].cl_id == c_mkt);
    CHECK(!r.fills[0].order_done);  // first slice of the market order
    CHECK(r.fills[1].order_done);   // its last slice
    CHECK(r.fills[2].cl_id == c_ioc);
    CHECK(!r.fills[2].order_done);  // 5 of 10: the remainder is cancelled
    CHECK(cancels == 1);  // the IOC remainder
    REQUIRE(rejects.size() == 3);
    CHECK(rejects[0].second == ex::Reject::FokNotFillable);
    CHECK(rejects[1].second == ex::Reject::PostOnlyWouldCross);
    CHECK(rejects[2].second == ex::Reject::UnknownSymbol);
    CHECK(r.rejects == 3);
    CHECK(r.max_abs_position == 13);
    // cash -(505 + 306 + 505) = -1316, position 13, mid (99 + 101) / 2 = 100, fees 390 micro
    CHECK(r.equity.back().second == doctest::Approx(-1316.0 + 1300.0 - 390e-6).epsilon(1e-12));
}

TEST_CASE("a trade through our price fills us whatever the queue; shrink keeps priority; modify to a new price requeues") {
    const std::string path = "bt_through_script.itch";
    {
        Script s(path);
        s.add(100, 1, 'B', 50, kP);        // 50 @ 100
        s.add(101, 2, 'B', 30, kP - 100);  // 30 @ 99
        s.exec(10'000, 2, 10);             // an aggressor sold through 100 down to 99: our bid at 100 is filled
        s.flush();
    }
    auto lat = bt::constant_latency(1 * kUs, 1 * kUs, 1 * kUs);
    Scripted s;
    ClientOrderId a = 0, b = 0;
    s.start = [&](bt::OrderSink& o) {
        a = o.send(limit(Side::Buy, 100, 4));
        b = o.send(limit(Side::Buy, 99, 4));
        o.set_timer(3 * kUs, 1);
    };
    s.timer = [&](std::uint64_t, bt::OrderSink& o) { o.modify(a, 100, 2); };  // shrink: keeps its place
    bt::ReplayVenue v(cfg(0, 40 * kUs), 2, s, *lat, {bt::QueueModelKind::RiskAverse, 2.0});
    const auto r = v.run(path);
    // `a` (100) is above the execution price 99 -> filled for its remaining 2 at 100; `b` queues behind 30 at 99: its
    // front is 30 - 10 = 20 afterwards, no fill.
    REQUIRE(r.fills.size() == 1);
    CHECK(r.fills[0].cl_id == a);
    CHECK(r.fills[0].qty == 2);
    CHECK(r.fills[0].px == 100);
    CHECK(r.fills[0].order_done);
    CHECK(v.queue_front(a) == -1);
    CHECK(v.queue_front(b) == 20);
}

TEST_CASE("cancel of an unknown or finished order is rejected; cancel of a resting order is acknowledged") {
    const std::string path = "bt_cancel_script.itch";
    {
        Script s(path);
        s.add(100, 1, 'B', 5, kP);
        s.flush();
    }
    auto lat = bt::constant_latency(1 * kUs, 1 * kUs, 1 * kUs);
    Scripted s;
    ClientOrderId a = 0;
    std::vector<ex::Reject> rej;
    int cancelled = 0;
    s.start = [&](bt::OrderSink& o) {
        a = o.send(limit(Side::Buy, 100, 4));
        o.set_timer(5 * kUs, 1);
        o.set_timer(10 * kUs, 2);
    };
    s.timer = [&](std::uint64_t t, bt::OrderSink& o) { o.cancel(a); (void)t; };
    s.reject = [&](ClientOrderId, ex::Reject r, bt::OrderSink&) { rej.push_back(r); };
    s.cancelled = [&](ClientOrderId c, bt::OrderSink&) { cancelled += c == a; };
    bt::ReplayVenue v(cfg(0, 40 * kUs), 2, s, *lat, {bt::QueueModelKind::RiskAverse, 2.0});
    const auto r = v.run(path);
    CHECK(cancelled == 1);
    REQUIRE(rej.size() == 1);
    CHECK(rej[0] == ex::Reject::UnknownOrder);
    CHECK(r.cancels == 2);
    CHECK(r.rejects == 1);
    CHECK(r.fills.empty());
}

TEST_CASE("replay twice: equal result hash; a different seed with random latency differs") {
    record_itch("bt_replay_twice.itch", 31, 90 * kSec);
    auto go = [](std::uint64_t seed) {
        bt::RunConfig c;
        c.seed = seed, c.start = 20 * kSec, c.end = 90 * kSec, c.tick_px4 = 100;
        auto mm = bt::make_demo_mm_naive({1, 1, 5, 1}, 1);
        auto lat = bt::lognormal_latency(80'000, 0.4, 40'000, 0.3, 20'000);
        return bt::run_replay(c, "bt_replay_twice.itch", 2, *mm, *lat, {bt::QueueModelKind::ProbPower, 2.0});
    };
    const auto a = go(1), b = go(1), c = go(2);
    CHECK(a.hash == b.hash);
    CHECK(a.fills.size() == b.fills.size());
    CHECK(a.orders_sent > 20);
    CHECK(a.hash != c.hash);
    CHECK(a.equity.size() == 71);  // 20 s .. 90 s
    std::printf("replay mm (prob2): orders=%lld fills=%zu pnl=%.3f\n", static_cast<long long>(a.orders_sent), a.fills.size(), a.final_pnl);
}

TEST_CASE("all four queue models run a market maker on a ZI feed; fill counts are reported, not ordered") {
    record_itch("bt_models.itch", 33, 120 * kSec);
    for (auto kind : {bt::QueueModelKind::RiskAverse, bt::QueueModelKind::ProbPower, bt::QueueModelKind::ProbLog,
                      bt::QueueModelKind::L3Fifo}) {
        bt::RunConfig c;
        c.seed = 1, c.start = 20 * kSec, c.end = 120 * kSec;
        auto mm = bt::make_demo_mm_naive({1, 1, 5, 1}, 1);
        auto lat = bt::constant_latency(50'000, 50'000, 50'000);
        const auto r = bt::run_replay(c, "bt_models.itch", 2, *mm, *lat, {kind, 2.0});
        std::printf("replay model %d: orders=%lld fills=%zu pnl=%.3f\n", static_cast<int>(kind),
                    static_cast<long long>(r.orders_sent), r.fills.size(), r.final_pnl);
        CHECK(r.orders_sent > 20);
        CHECK(r.hash != 0);
    }
}
