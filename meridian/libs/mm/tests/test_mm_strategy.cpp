// MmStrategy: scripted quote logic against a fake book and sink (exact), then runs in SimVenue (smoke, bound, ledger,
// determinism on 1 / 4 / 16 threads) and the depth probe.
#include <qc/test.hpp>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/mm/glft.hpp"
#include "meridian/mm/mm_experiment.hpp"
#include "meridian/mm/mm_strategy.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::mm;
using meridian::testing::soft_true;
using qc::test::close;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;

namespace {
constexpr Ts kSec = 1'000'000'000;

struct FakeBook final : ex::detail::IBook {
    Px bid = 99, ask = 101;
    Px best_bid() const override { return bid; }
    Px best_ask() const override { return ask; }
    Qty qty_at(Side, Px) const override { return 0; }
    int depth(Side, std::span<ex::Level>) const override { return 0; }
    std::int64_t queue_ahead(OrderId) const override { return -1; }
    Px last_trade_px() const override { return kNoPx; }
    ex::Phase phase() const override { return ex::Phase::Continuous; }
};

struct FakeSink final : bt::OrderSink {
    struct Sent {
        ex::NewOrder n;
        ClientOrderId cl;
    };
    std::vector<Sent> sent;
    std::vector<ClientOrderId> cancelled;
    struct Mod {
        ClientOrderId cl;
        Px px;
        Qty qty;
    };
    std::vector<Mod> modified;
    Ts t = 0;
    ClientOrderId next = 1;
    ClientOrderId send(const ex::NewOrder& n) override {
        sent.push_back({n, next});
        return next++;
    }
    void cancel(ClientOrderId c) override { cancelled.push_back(c); }
    void modify(ClientOrderId c, Px p, Qty q) override { modified.push_back({c, p, q}); }
    void set_timer(Ts, std::uint64_t) override {}
    Ts now() const override { return t; }
    const Sent* last(Side s) const {
        for (auto it = sent.rbegin(); it != sent.rend(); ++it)
            if (it->n.side == s) return &*it;
        return nullptr;
    }
};

MmConfig config(MmConfig::Model m) {
    MmConfig c;
    c.model = m, c.gamma = 0.1, c.k = 0.5, c.A = 0.3, c.sigma0 = 0.3, c.horizon_s = 60.0, c.max_inv = 10, c.size = 1;
    return c;
}

// The quotes the strategy must send for a mid of 100 and inventory q at sigma = sigma0 (no vol data yet).
void expected_quotes(const MmConfig& c, double q, double mid, Px& bid, Px& ask) {
    const double s = c.sigma0;
    double b, a;
    if (c.model == MmConfig::Model::Glft) {
        const Quotes qt = glft_closed_form(q, GlftParams{c.gamma, s, c.k, c.A, c.max_inv / static_cast<int>(c.size)});
        b = mid - qt.bid_off, a = mid + qt.ask_off;
    } else {
        const double s2 = c.gamma * s * s * c.horizon_s, sp = s2 + 2.0 / c.gamma * std::log1p(c.gamma / c.k);
        const double r = c.model == MmConfig::Model::AvellanedaStoikov ? mid - q * s2 : mid;
        b = r - 0.5 * sp, a = r + 0.5 * sp;
    }
    bid = static_cast<Px>(std::floor(std::fmin(b, mid - 1.0))), ask = static_cast<Px>(std::ceil(std::fmax(a, mid + 1.0)));
}

bt::FillReport fill(ClientOrderId cl, Side s, Px px, Qty q, Ts ts, bool done = true) {
    bt::FillReport f;
    f.cl_id = cl, f.px = px, f.qty = q, f.side = s, f.maker = true, f.ts = ts, f.order_done = done;
    return f;
}
}  // namespace

TEST_CASE("quote logic: Symmetric, AS and GLFT quotes at q = 0 and after a fill [H, exact]") {
    for (const auto model : {MmConfig::Model::Symmetric, MmConfig::Model::AvellanedaStoikov, MmConfig::Model::Glft}) {
        const MmConfig c = config(model);
        MmStrategy s(c, 1);
        FakeBook book;
        const ex::BookView view(&book);
        FakeSink sink;
        s.on_start(sink);
        s.on_book_for(1, view, sink);
        REQUIRE(sink.sent.size() == 2);
        Px eb, ea;
        expected_quotes(c, 0, 100.0, eb, ea);
        CHECK(sink.last(Side::Buy)->n.px == eb);
        CHECK(sink.last(Side::Sell)->n.px == ea);
        CHECK((sink.last(Side::Buy)->n.flags & ex::kPostOnly) != 0);
        CHECK(sink.last(Side::Buy)->n.qty == 1);
        CHECK(eb < 100);
        CHECK(ea > 100);
        // a second book update while both are pending sends nothing
        sink.t = 1 * kSec;
        s.on_book_for(1, view, sink);
        CHECK(sink.sent.size() == 2);
        const ClientOrderId bid_cl = sink.last(Side::Buy)->cl, ask_cl = sink.last(Side::Sell)->cl;
        s.on_ack(bid_cl, 1, sink);
        s.on_ack(ask_cl, 2, sink);
        // the bid is hit: inventory +3 in three fills of three separate bids would need more orders; use one 3-lot fill
        sink.t = 2 * kSec;
        s.on_fill(fill(bid_cl, Side::Buy, eb, 1, 2 * kSec), sink);
        CHECK(s.position() == 1);
        // re-quote with the bid slot free again: a new bid appears, the ask moves (AS / GLFT skew) or stays (Symmetric)
        sink.t = 3 * kSec;
        s.on_book_for(1, view, sink);
        CHECK(sink.sent.size() == 3);
        Px b1, a1;
        expected_quotes(c, 1, 100.0, b1, a1);
        CHECK(sink.last(Side::Buy)->n.px == b1);
        if (a1 != ea) {
            REQUIRE(sink.modified.size() == 1);
            CHECK(sink.modified[0].cl == ask_cl);
            CHECK(sink.modified[0].px == a1);
            CHECK(sink.modified[0].qty == 1);
        } else {
            CHECK(sink.modified.empty());
        }
    }
}

TEST_CASE("AS and GLFT skew quotes against inventory, Symmetric does not [H]") {
    // q = +4 lots long: the ask must come down and the bid go down relative to q = 0 for AS and GLFT.
    for (const auto model : {MmConfig::Model::AvellanedaStoikov, MmConfig::Model::Glft, MmConfig::Model::Symmetric}) {
        MmConfig c = config(model);
        c.sigma0 = 1.0;  // a big sigma so the skew exceeds a tick: gamma sigma^2 H = 6 ticks per lot (AS)
        Px b0, a0, b4, a4;
        expected_quotes(c, 0, 100.0, b0, a0);
        expected_quotes(c, 4, 100.0, b4, a4);
        if (model == MmConfig::Model::Symmetric) {
            CHECK(b4 == b0);
            CHECK(a4 == a0);
        } else {
            CHECK(b4 < b0);
            CHECK(a4 < a0);
        }
        // and the strategy follows: drive 4 fills, then look at what it modifies to
        MmStrategy s(c, 1);
        FakeBook book;
        const ex::BookView view(&book);
        FakeSink sink;
        s.on_start(sink);
        s.on_book_for(1, view, sink);
        const ClientOrderId ask_cl = sink.last(Side::Sell)->cl;
        s.on_ack(ask_cl, 2, sink);
        for (int i = 0; i < 4; ++i) {
            sink.t = (i + 1) * kSec;
            s.on_fill(fill(sink.last(Side::Buy)->cl, Side::Buy, 98, 1, sink.t), sink);
            s.on_book_for(1, view, sink);  // a fresh bid is sent after each fill (the slot is idle); the ask is modified
            if (!sink.modified.empty()) s.on_ack(ask_cl, 2, sink);
        }
        CHECK(s.position() == 4);
        sink.t = 6 * kSec;
        s.on_book_for(1, view, sink);
        if (model != MmConfig::Model::Symmetric) {
            REQUIRE(!sink.modified.empty());
            CHECK(sink.modified.back().px == a4);
        }
    }
}

TEST_CASE("the inventory bound removes the side that would exceed it [H]") {
    MmConfig c = config(MmConfig::Model::AvellanedaStoikov);
    c.max_inv = 2, c.size = 1;
    MmStrategy s(c, 1);
    FakeBook book;
    const ex::BookView view(&book);
    FakeSink sink;
    s.on_start(sink);
    s.on_book_for(1, view, sink);
    for (int i = 0; i < 2; ++i) {
        sink.t = (i + 1) * kSec;
        s.on_fill(fill(sink.last(Side::Buy)->cl, Side::Buy, 98, 1, sink.t), sink);
        s.on_book_for(1, view, sink);
    }
    CHECK(s.position() == 2);
    const std::size_t sent_before = sink.sent.size();
    sink.t = 4 * kSec;
    s.on_book_for(1, view, sink);
    // no new bid: position + 1 > max_inv
    CHECK(sink.sent.size() == sent_before);
    // flip to short -2: no new ask
    MmStrategy t(c, 1);
    FakeSink s2;
    t.on_start(s2);
    t.on_book_for(1, view, s2);
    for (int i = 0; i < 2; ++i) {
        s2.t = (i + 1) * kSec;
        t.on_fill(fill(s2.last(Side::Sell)->cl, Side::Sell, 102, 1, s2.t), s2);
        t.on_book_for(1, view, s2);
    }
    CHECK(t.position() == -2);
    const std::size_t n2 = s2.sent.size();
    s2.t = 4 * kSec;
    t.on_book_for(1, view, s2);
    CHECK(s2.sent.size() == n2);
}

TEST_CASE("reject handling: post-only reject frees the slot, a refused modify keeps the order [H]") {
    const MmConfig c = config(MmConfig::Model::Symmetric);
    MmStrategy s(c, 1);
    FakeBook book;
    const ex::BookView view(&book);
    FakeSink sink;
    s.on_start(sink);
    s.on_book_for(1, view, sink);
    const ClientOrderId bid_cl = sink.last(Side::Buy)->cl, ask_cl = sink.last(Side::Sell)->cl;
    s.on_reject(bid_cl, ex::Reject::PostOnlyWouldCross, sink);
    CHECK(s.stats().post_only_rejects == 1);
    s.on_ack(ask_cl, 5, sink);
    sink.t = 1 * kSec;
    s.on_book_for(1, view, sink);
    CHECK(sink.sent.size() == 3);  // the bid slot was freed and re-quoted
    // move the market: the ask is modified; the exchange refuses (UnknownOrder): the slot returns to Live, no other-reject
    book.bid = 109, book.ask = 111;
    sink.t = 2 * kSec;
    s.on_book_for(1, view, sink);
    REQUIRE(sink.modified.size() == 1);
    s.on_reject(ask_cl, ex::Reject::UnknownOrder, sink);
    CHECK(s.stats().other_rejects == 0);
    CHECK(s.stats().unknown_order_rejects == 1);
    // a BadPx counts as other
    const ClientOrderId b2 = sink.last(Side::Buy)->cl;
    s.on_reject(b2, ex::Reject::BadPx, sink);
    CHECK(s.stats().other_rejects == 1);
}

TEST_CASE("time-weighted inventory statistics and markouts [H, exact]") {
    const MmConfig c = config(MmConfig::Model::Symmetric);
    MmStrategy s(c, 1);
    FakeBook book;
    const ex::BookView view(&book);
    FakeSink sink;
    s.on_start(sink);
    s.on_book_for(1, view, sink);
    const ClientOrderId bid_cl = sink.last(Side::Buy)->cl;
    sink.t = 10 * kSec;
    s.on_fill(fill(bid_cl, Side::Buy, 98, 1, 10 * kSec), sink);  // position 0 for 10 s, then 1 for 10 s
    book.bid = 100, book.ask = 102;                              // mid 101 after the fill at 98: markout +3 per lot
    sink.t = 11 * kSec + 1;
    s.on_book_for(1, view, sink);
    sink.t = 20 * kSec;
    s.on_end(sink);
    const MmStats& st = s.stats();
    CHECK(close(st.mean_q, 0.5, 1e-12));
    CHECK(close(st.sd_q, 0.5, 1e-12));
    CHECK(close(st.mean_abs_q, 0.5, 1e-12));
    CHECK(st.max_abs_q == 1);
    CHECK(st.fills == 1);
    CHECK(st.markout_1s_n == 1);
    CHECK(close(st.markout_1s, 3.0, 1e-12));
    CHECK(st.markout_10s_n == 0);
}

TEST_CASE("bad configurations throw") {
    for (int i = 0; i < 6; ++i) {
        MmConfig c = config(MmConfig::Model::Glft);
        if (i == 0) c.gamma = 0.0;
        if (i == 1) c.max_inv = 0;
        if (i == 2) c.size = 20;  // bigger than max_inv
        if (i == 3) c.k = 0.0;
        if (i == 4) c.requote_ns = 0;
        if (i == 5) c.horizon_s = 0.0;
        CHECK_THROWS_AS(MmStrategy(c, 1), std::invalid_argument);
    }
}

namespace {
#ifdef MERIDIAN_TSAN
constexpr Ts kHour = 120 * kSec;
constexpr Ts kBurn = 30 * kSec;
#else
constexpr Ts kHour = 3600 * kSec;
constexpr Ts kBurn = 1800 * kSec;
#endif

RunSpec spec(MmConfig::Model m, std::uint64_t seed, bool zi = false) {
    RunSpec r;
    r.cfg = config(m);
    r.seed = seed, r.burn_ns = zi ? 60 * kSec : kBurn, r.run_ns = kHour, r.zi_market = zi;
    return r;
}
}  // namespace

TEST_CASE("smoke: AS and GLFT run a simulated hour on the latent crowd, no rejects but post-only, inventory in bounds [H]") {
    for (const auto m : {MmConfig::Model::AvellanedaStoikov, MmConfig::Model::Glft, MmConfig::Model::Symmetric}) {
        const RunSummary r = run_mm(spec(m, 11));
        MESSAGE("model " << static_cast<int>(m) << ": fills " << r.fills << " pnl " << r.pnl << " sd(q) " << r.st.sd_q << " max|q| "
                         << r.st.max_abs_q << " orders " << r.st.orders << " modifies " << r.st.modifies << " post-only rejects "
                         << r.st.post_only_rejects << " sigma_final " << r.st.sigma_final);
        CHECK(r.st.other_rejects == 0);
        CHECK(r.rejects == r.st.post_only_rejects + r.st.unknown_order_rejects);  // races with our own fills only
        CHECK(r.st.max_abs_q <= 10);
        CHECK(std::isfinite(r.pnl));
        CHECK(r.st.sigma_final > 0.0);
#ifndef MERIDIAN_TSAN
        CHECK(r.fills > 0);
        CHECK(r.st.orders > 10);
#endif
        CHECK(r.equity.size() >= 2);
    }
}

TEST_CASE("ledger: the strategy's position equals the signed sum of the venue's fills; bound holds on a busy market [H]") {
    // The latent crowd, a tight bound (max_inv = 2) so the bound binds, run through run_sim to see the venue's fills.
    exchange::Engine eng({1u << 16});
    flow::SimConfig sc;
    sc.seed = 5, sc.horizon = kBurn + kHour, sc.sym = flow::sim_symbol(1);
    flow::MarketSim sim(sc, eng);
    sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    MmConfig c = config(MmConfig::Model::Symmetric);
    c.max_inv = 2, c.size = 1;
    MmStrategy strat(c, 1);
    bt::RunConfig rc;
    rc.seed = 5, rc.start = kBurn, rc.end = kBurn + kHour;
    const auto lat = bt::lognormal_latency(200'000, 0.3, 300'000, 0.3, 100'000);
    const bt::BacktestResult r = bt::run_sim(rc, sim, eng, 1, strat, *lat);
    Qty pos = 0, peak = 0;
    std::int64_t at_bound = 0;
    for (const bt::FillReport& f : r.fills) {
        pos += f.side == Side::Buy ? f.qty : -f.qty;
        peak = std::max<Qty>(peak, std::llabs(pos));
        at_bound += std::llabs(pos) == c.max_inv;
    }
    MESSAGE("fills " << r.fills.size() << " final position " << pos << " peak " << peak << " fills landing on the bound " << at_bound
                     << " rejects " << r.rejects);
    CHECK(pos == strat.position());
    CHECK(peak <= c.max_inv);
    CHECK(r.max_abs_position <= c.max_inv);
    CHECK(strat.stats().other_rejects == 0);
#ifndef MERIDIAN_TSAN
    CHECK(r.fills.size() > 50);
    CHECK(at_bound > 0);  // the bound was actually reached, so the test exercises it
#endif
}

TEST_CASE("UnknownOrder rejects are fill races: they need market data to overtake the fill report [mechanism]") {
    // Same market and strategy; only the order of the two downstream delays changes. If the book update caused by our
    // fill arrives before the fill report (data faster than ack), the strategy modifies an order that is already gone.
    std::int64_t unknown[2] = {0, 0}, fills[2] = {0, 0}, other[2] = {0, 0};
    for (int fast_ack = 0; fast_ack < 2; ++fast_ack) {
        exchange::Engine eng({1u << 16});
        flow::SimConfig sc;
        sc.seed = 5, sc.horizon = kBurn + kHour, sc.sym = flow::sim_symbol(1);
        flow::MarketSim sim(sc, eng);
        sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
        sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
        MmStrategy strat(config(MmConfig::Model::AvellanedaStoikov), 1);
        bt::RunConfig rc;
        rc.seed = 5, rc.start = kBurn, rc.end = kBurn + kHour;
        // entry, market data, ack
        const auto lat = fast_ack ? bt::constant_latency(200'000, 300'000, 100'000) : bt::constant_latency(200'000, 100'000, 300'000);
        const bt::BacktestResult r = bt::run_sim(rc, sim, eng, 1, strat, *lat);
        unknown[fast_ack] = strat.stats().unknown_order_rejects, other[fast_ack] = strat.stats().other_rejects;
        fills[fast_ack] = static_cast<std::int64_t>(r.fills.size());
    }
    MESSAGE("data before ack: " << unknown[0] << " UnknownOrder / " << fills[0] << " fills; ack before data: " << unknown[1] << " / " << fills[1]);
    CHECK(other[0] == 0);
    CHECK(other[1] == 0);
#ifndef MERIDIAN_TSAN
    CHECK(unknown[0] > 0);
    CHECK(unknown[1] < unknown[0]);
    soft_true("soft_mm_no_unknown_order_when_ack_first", unknown[1] <= 2);
#endif
}

TEST_CASE("determinism: the same spec twice, and a batch on 1, 4 and 16 threads, agree bit for bit [H]") {
    std::vector<RunSpec> specs;
    for (const auto m : {MmConfig::Model::Symmetric, MmConfig::Model::AvellanedaStoikov, MmConfig::Model::Glft})
        for (std::uint64_t seed : {21, 22}) {
            RunSpec s = spec(m, seed, true);
            s.run_ns = 120 * kSec;
            specs.push_back(s);
        }
    const RunSummary a = run_mm(specs[2]), b = run_mm(specs[2]);
    CHECK(a.hash == b.hash);
    CHECK(a.pnl == b.pnl);
    const auto r1 = run_mm_batch(specs, 1), r4 = run_mm_batch(specs, 4), r16 = run_mm_batch(specs, 16);
    for (std::size_t i = 0; i < specs.size(); ++i) {
        CHECK(r1[i].hash == r4[i].hash);
        CHECK(r1[i].hash == r16[i].hash);
        CHECK(r1[i].pnl == r4[i].pnl);
        CHECK(r1[i].pnl == r16[i].pnl);
        CHECK(r1[i].st.sd_q == r16[i].st.sd_q);
        CHECK(r1[i].equity == r4[i].equity);
    }
    CHECK(r1[2].hash == a.hash);
}

TEST_CASE("DepthProbe measures exposure and fills per depth on a ZI market [H bookkeeping]") {
    exchange::Engine eng({1u << 15});
    flow::SimConfig sc;
    sc.seed = 8, sc.horizon = 620 * kSec, sc.sym = flow::sim_symbol(1);
    flow::MarketSim sim(sc, eng);
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    ProbeConfig pc;
    pc.max_depth = 5;
    DepthProbe probe(pc, 1);
    bt::RunConfig rc;
    rc.seed = 8, rc.start = 20 * kSec, rc.end = 620 * kSec;
    const auto lat = bt::constant_latency(200'000, 300'000, 300'000);
    (void)bt::run_sim(rc, sim, eng, 1, probe, *lat);
    double orders = 0, exposure = 0, fills = 0;
    for (const ProbeBucket& b : probe.buckets()) {
        orders += b.orders, exposure += b.exposure_s, fills += b.fills;
        CHECK(b.exposure_s <= b.orders * 2.0 + 1e-9);  // a probe lives one dwell (2 s) at most
        if (b.orders > 0) CHECK(b.depth_sum / b.orders >= 0.0);
    }
    MESSAGE("probe orders " << orders << " exposure " << exposure << " s, fills " << fills);
    CHECK(orders > 100);  // 600 s / 2 s dwell x 2 sides, minus rejects
    CHECK(exposure > 100.0);
    CHECK(fills <= orders);
}
