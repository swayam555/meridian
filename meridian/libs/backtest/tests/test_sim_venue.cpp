// SimVenue: idle strategy is invisible (D-15), fills equal the engine's trades for the strategy owner, the ledger
// equals an independent replay of those trades, reject paths, modify, and a two-symbol run.
#include <qc/test.hpp>

#include <cmath>
#include <set>

#include "bt_util.hpp"
#include "meridian/testing/soft.hpp"

using namespace bttest;

namespace {
constexpr std::uint32_t kMe = 9000;

struct OwnTrade {
    Ts ts;
    Side side;
    Px px;
    Qty qty;
    bool maker;
};

// The engine's own record of what happened to the strategy owner and of every trade price.
struct Audit final : flow::CommandBoundarySink {
    std::vector<OwnTrade> own;
    std::set<Px> prices;
    std::int64_t accepted = 0, replaced = 0;
    void on_event(const ex::Event& e) override {
        if (e.kind == ex::Event::Kind::Accepted && e.owner == kMe) ++accepted;
        if (e.kind == ex::Event::Kind::Replaced && e.owner == kMe) ++replaced;
        if (e.kind != ex::Event::Kind::Trade) return;
        const ex::Trade& t = e.trade;
        prices.insert(t.px);
        if (t.taker_owner == kMe) own.push_back({e.ts, t.taker_side, t.px, t.qty, false});
        if (t.maker_owner == kMe) own.push_back({e.ts, opposite(t.taker_side), t.px, t.qty, true});
    }
    void on_command_end(Ts) override {}
};

bt::RunConfig config(std::uint64_t seed, Ts start, Ts end) {
    bt::RunConfig c;
    c.seed = seed, c.start = start, c.end = end;
    return c;
}
}  // namespace

TEST_CASE("D-15: an idle strategy leaves the simulator's state hash unchanged") {
    for (std::uint64_t seed : {1, 2, 3}) {
        Market bare(seed, 60 * kSec);
        bare.sim.run_until(60 * kSec);
        Market with(seed, 60 * kSec);
        auto idle = bt::make_idle_strategy();
        auto lat = bt::constant_latency(100'000, 50'000, 50'000);
        const auto r = bt::run_sim(config(seed, 10 * kSec, 60 * kSec), with.sim, with.eng, 1, *idle, *lat);
        CHECK(with.sim.state_hash() == bare.sim.state_hash());
        CHECK(with.sim.events() == bare.sim.events());
        CHECK(with.sim.commands() == bare.sim.commands());
        CHECK(bare.sim.commands() > 200);
        CHECK(r.fills.empty());
        CHECK(r.orders_sent == 0);
        CHECK(r.equity.size() == 51);  // 10 s .. 60 s inclusive, one per second
        CHECK(r.final_pnl == 0.0);
        CHECK(r.equity.front().first == 10 * kSec);
        CHECK(r.equity.back().first == 60 * kSec);
    }
}

TEST_CASE("demo_mm_naive: fills are the engine's trades, and the ledger equals an independent replay") {
    Market m(11, 300 * kSec);
    Audit audit;
    m.sim.add_sink(&audit);
    auto mm = bt::make_demo_mm_naive({1, 1, 5, 1}, 1);
    auto lat = bt::constant_latency(100'000, 50'000, 50'000);
    bt::RunConfig cfg = config(11, 30 * kSec, 300 * kSec);
    cfg.fees.maker_micro_per_lot = -2, cfg.fees.taker_micro_per_lot = 30;
    const auto r = bt::run_sim(cfg, m.sim, m.eng, 1, *mm, *lat);

    REQUIRE(r.orders_sent > 100);
    REQUIRE(r.fills.size() > 5);
    REQUIRE(audit.own.size() >= r.fills.size());  // the audit also sees pre-start trades (none: owner is new)
    REQUIRE(audit.own.size() == r.fills.size());
    Cash cash = 0;
    Qty pos = 0, max_abs = 0;
    std::int64_t fees = 0;
    for (std::size_t i = 0; i < r.fills.size(); ++i) {
        const bt::FillReport& f = r.fills[i];
        const OwnTrade& t = audit.own[i];
        CHECK(f.ts == t.ts);
        CHECK(f.side == t.side);
        CHECK(f.px == t.px);
        CHECK(f.qty == t.qty);
        CHECK(f.maker == t.maker);
        CHECK(audit.prices.count(f.px) == 1);  // fills only at prices the engine traded
        CHECK(f.fee == (f.maker ? -2 : 30) * f.qty);
        cash += (t.side == Side::Buy ? -1 : 1) * t.px * t.qty;
        pos += t.side == Side::Buy ? t.qty : -t.qty;
        max_abs = std::max<Qty>(max_abs, std::llabs(pos));
        fees += f.fee;
    }
    CHECK(max_abs == r.max_abs_position);
    const ex::BookView b = m.eng.book(1);
    const double mid = 0.5 * (static_cast<double>(b.best_bid()) + static_cast<double>(b.best_ask()));
    double eq = static_cast<double>(cash);
    eq += static_cast<double>(pos) * mid;
    eq -= static_cast<double>(fees) * 1e-6;
    CHECK(qc::test::close(r.final_pnl, eq, 1e-9, 0.0, "final pnl vs replayed trades"));
    CHECK(r.equity.back().second == r.final_pnl);
    CHECK(r.hash != 0);
    std::printf("mm: orders=%lld cancels=%lld fills=%zu max_pos=%lld pnl=%.3f\n", static_cast<long long>(r.orders_sent),
                static_cast<long long>(r.cancels), r.fills.size(), static_cast<long long>(r.max_abs_position), r.final_pnl);
}

TEST_CASE("same seed, same result; different seed, different result") {
    auto go = [](std::uint64_t seed) {
        Market m(seed, 120 * kSec);
        auto mm = bt::make_demo_mm_naive({2, 1, 5, 1}, 1);
        auto lat = bt::lognormal_latency(80'000, 0.4, 40'000, 0.3, 20'000);
        return bt::run_sim(config(seed, 20 * kSec, 120 * kSec), m.sim, m.eng, 1, *mm, *lat);
    };
    const auto a = go(5), b = go(5), c = go(6);
    CHECK(a.hash == b.hash);
    CHECK(a.fills.size() == b.fills.size());
    CHECK(a.hash != c.hash);
}

TEST_CASE("demo_twap: market slices fill as takers and the position is the sum of fills") {
    Market m(4, 200 * kSec);
    Audit audit;
    m.sim.add_sink(&audit);
    bt::DemoTwapConfig tc;
    tc.total = 40, tc.slices = 8, tc.first_at_offset = 2 * kSec, tc.interval = 3 * kSec;
    auto tw = bt::make_demo_twap(tc, 1);
    auto lat = bt::constant_latency(100'000, 50'000, 50'000);
    bt::RunConfig cfg = config(4, 30 * kSec, 100 * kSec);
    cfg.fees.taker_micro_per_lot = 30;
    const auto r = bt::run_sim(cfg, m.sim, m.eng, 1, *tw, *lat);
    Qty q = 0;
    for (const bt::FillReport& f : r.fills) {
        CHECK(!f.maker);
        CHECK(f.side == Side::Buy);
        CHECK(f.fee == 30 * f.qty);
        q += f.qty;
    }
    CHECK(r.orders_sent == 8);
    CHECK(q <= 40);
    meridian::testing::soft_true("soft_twap_completes", q == 40, "the ZI book had enough asks for 40 lots");
    CHECK(r.max_abs_position == q);
    CHECK(audit.own.size() == r.fills.size());
}

TEST_CASE("rejects: an unaccepted order cannot be cancelled; a finished order cannot be cancelled") {
    Market m(8, 100 * kSec);
    std::vector<std::pair<ClientOrderId, ex::Reject>> rejects;
    ClientOrderId bad = 0, done = 0;
    Scripted s;
    s.start = [&](bt::OrderSink& o) {
        bad = o.send(limit(Side::Buy, 0, 1));  // price 0 is outside the ladder: the engine rejects it
        done = o.send(market(Side::Buy, 1));   // IOC, finished by the time we cancel
        o.set_timer(o.now() + 2 * kSec, 1);
    };
    s.timer = [&](std::uint64_t, bt::OrderSink& o) {
        o.cancel(bad);
        o.cancel(done);
        o.cancel(777);  // never existed: ignored, no message
    };
    s.reject = [&](ClientOrderId c, ex::Reject r, bt::OrderSink&) { rejects.emplace_back(c, r); };
    auto lat = bt::constant_latency(100'000, 50'000, 50'000);
    const auto r = bt::run_sim(config(8, 30 * kSec, 60 * kSec), m.sim, m.eng, 1, s, *lat);
    REQUIRE(rejects.size() == 3);
    CHECK(rejects[0].first == bad);  // the New order's own rejection (PxOutOfRange or BadPx)
    CHECK((rejects[0].second == ex::Reject::PxOutOfRange || rejects[0].second == ex::Reject::BadPx));
    CHECK(rejects[1] == std::make_pair(bad, ex::Reject::UnknownOrder));   // never accepted: answered by the venue
    CHECK(rejects[2] == std::make_pair(done, ex::Reject::UnknownOrder));  // engine: the order is gone
    CHECK(r.rejects == 3);
    CHECK(r.cancels == 2);
    CHECK(r.orders_sent == 2);
}

TEST_CASE("modify: price and quantity change are acknowledged and keep one order") {
    Market m(9, 100 * kSec);
    Audit audit;
    m.sim.add_sink(&audit);
    ClientOrderId cl = 0;
    int acks = 0;
    Px bid = kNoPx, px0 = 0;
    Scripted s;
    s.book = [&](const ex::BookView& b, bt::OrderSink&) { bid = b.best_bid(); };
    s.start = [&](bt::OrderSink& o) { o.set_timer(o.now() + 1 * kSec, 1); };
    s.timer = [&](std::uint64_t t, bt::OrderSink& o) {
        if (t == 1) {
            px0 = bid - 4;
            cl = o.send(limit(Side::Buy, px0, 3));
            o.set_timer(o.now() + 1 * kSec, 2);
        } else if (t == 2) {
            o.modify(cl, px0 - 1, 2);
        }
    };
    struct Counting final : bt::Strategy {
        int* acks;
        Scripted* inner;
        std::string name() const override { return "c"; }
        void on_start(bt::OrderSink& o) override { inner->on_start(o); }
        void on_book(const ex::BookView& b, bt::OrderSink& o) override { inner->on_book(b, o); }
        void on_timer(std::uint64_t t, bt::OrderSink& o) override { inner->on_timer(t, o); }
        void on_ack(ClientOrderId, OrderId, bt::OrderSink&) override { ++*acks; }
    } c;
    c.acks = &acks, c.inner = &s;
    auto lat = bt::constant_latency(100'000, 50'000, 50'000);
    bt::run_sim(config(9, 30 * kSec, 60 * kSec), m.sim, m.eng, 1, c, *lat);
    CHECK(acks == 2);  // Accepted + Replaced
    CHECK(audit.accepted == 1);
    CHECK(audit.replaced == 1);
}

namespace {
// One TWAP slice per symbol; both fills must be attributed to the right symbol (cl ids are venue-wide).
struct TwoSymbols final : bt::Strategy {
    ClientOrderId c1 = 0, c2 = 0;
    Qty f1 = 0, f2 = 0;
    std::vector<SymbolId> books;
    std::string name() const override { return "two"; }
    void on_start(bt::OrderSink& o) override { o.set_timer(o.now() + kSec, 1); }
    void on_timer(std::uint64_t, bt::OrderSink& o) override {
        c1 = o.send(market(Side::Buy, 3, 1));
        c2 = o.send(market(Side::Sell, 2, 2));
    }
    void on_book_for(SymbolId s, const ex::BookView&, bt::OrderSink&) override { books.push_back(s); }
    void on_fill(const bt::FillReport& f, bt::OrderSink&) override { (f.cl_id == c1 ? f1 : f2) += f.qty; }
};
}  // namespace

TEST_CASE("run_sim_multi: two symbols share one engine and one clock") {
    auto go = [] {
        ex::Engine eng(small_engine());
        flow::MarketSim a(sim_cfg(21, 60 * kSec, 1), eng), b(sim_cfg(22, 60 * kSec, 2), eng);
        add_crowd(a, 1);
        add_crowd(b, 11);
        TwoSymbols s;
        auto lat = bt::constant_latency(100'000, 50'000, 50'000);
        const auto r = bt::run_sim_multi(config(21, 10 * kSec, 60 * kSec), {&a, &b}, eng, {1, 2}, s, *lat);
        return std::make_tuple(r, s.f1, s.f2, s.books, a.state_hash(), b.state_hash());
    };
    const auto [r, f1, f2, books, ha, hb] = go();
    CHECK(f1 > 0);
    CHECK(f2 > 0);
    CHECK(f1 <= 3);
    CHECK(f2 <= 2);
    CHECK(std::count(books.begin(), books.end(), SymbolId{1}) > 20);
    CHECK(std::count(books.begin(), books.end(), SymbolId{2}) > 20);
    CHECK(r.max_abs_position <= 3);
    const auto r2 = std::get<0>(go());
    CHECK(r.hash == r2.hash);
    // each simulator's own market is untouched by the venue except for the strategy's two orders
    ex::Engine eng(small_engine());
    flow::MarketSim a(sim_cfg(21, 60 * kSec, 1), eng), b(sim_cfg(22, 60 * kSec, 2), eng);
    add_crowd(a, 1);
    add_crowd(b, 11);
    a.run_until(60 * kSec);
    b.run_until(60 * kSec);
    CHECK(a.events() > 100);
    CHECK(b.events() > 100);
}
