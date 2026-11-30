// Acts 2, 3 and 5: the matching engine, the wire (ITCH 5.0-style over MoldUDP64) and the simulated market.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <qc/csv.hpp>
#include <qc/stats.hpp>
#include <qc/timer.hpp>

#include "../libs/exchange/apps/full_flow.hpp"
#include "../libs/exchange/apps/scenarios.hpp"
#include "../libs/feed/apps/session.hpp"
#include "demo_acts.hpp"
#include "meridian/feed/mold.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/hawkes.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/flow/ofi.hpp"

namespace meridian::demo {
namespace ex = meridian::exchange;

namespace {
void order_type_walk() {
    using namespace ex;
    ex::demo::Script s;
    std::printf("Order types and STP modes (one symbol, every event printed):\n");
    for (Px p = 101; p <= 103; ++p) s.order(("sell 10 @ " + std::to_string(p)).c_str(), Side::Sell, 10, p);
    for (Px p = 99; p >= 97; --p) s.order(("buy 10 @ " + std::to_string(p)).c_str(), Side::Buy, 10, p);
    s.order("market buy 4", Side::Buy, 4, kNoPx, OrdType::Market);
    s.order("limit buy 8 @ 101 (partial fill, rests)", Side::Buy, 8, 101);
    s.order("iceberg sell 30 @ 102 showing 5", Side::Sell, 30, 102, OrdType::Limit, kNoPx, 5);
    s.order("buy stop 5, trigger 102", Side::Buy, 5, kNoPx, OrdType::Stop, 102);
    s.order("buy 18 @ 102 (hits the iceberg and fires the stop)", Side::Buy, 18, 102);
    s.book();
    if (s.status() != 0) throw std::runtime_error("act 2: invariant failed in the walk");
}

// Time-in-force flags and the four STP modes, which Script::order does not expose.
void tif_and_stp_walk() {
    using namespace ex;
    ex::Engine eng({1024});
    SymbolSpec spec;
    spec.id = 1, spec.name = "DEMO", spec.tick_px4 = 100, spec.min_px = 1, spec.max_px = 200, spec.ref_px = 100;
    eng.add_symbol(spec);
    ex::demo::Printer print;
    Ts ts = 0;
    auto send = [&](const char* what, OwnerId owner, Side side, Qty qty, Px px, Tif tif, std::uint16_t flags, StpMode stp) {
        Command c;
        c.ts = ++ts;
        c.n.sym = 1, c.n.owner = owner, c.n.side = side, c.n.qty = qty, c.n.px = px, c.n.tif = tif, c.n.flags = flags;
        c.n.stp = stp, c.n.stp_group = stp == StpMode::None ? 0u : 7u;
        std::printf("> %s\n", what);
        eng.submit(c, print);
    };
    send("sell 10 @ 101 (STP group 7)", 1, Side::Sell, 10, 101, Tif::Gtc, 0, StpMode::CancelNewest);
    send("IOC buy 15 @ 101", 2, Side::Buy, 15, 101, Tif::Ioc, 0, StpMode::None);
    send("sell 10 @ 101 (group 7)", 1, Side::Sell, 10, 101, Tif::Day, 0, StpMode::CancelNewest);
    send("FOK buy 20 @ 101 (not fillable)", 2, Side::Buy, 20, 101, Tif::Fok, 0, StpMode::None);
    send("post-only buy @ 101 (would cross)", 2, Side::Buy, 1, 101, Tif::Day, kPostOnly, StpMode::None);
    send("own buy, STP cancel-newest", 1, Side::Buy, 5, 101, Tif::Day, 0, StpMode::CancelNewest);
    send("own buy, STP cancel-oldest", 1, Side::Buy, 5, 101, Tif::Day, 0, StpMode::CancelOldest);
    send("own sell, STP cancel-both", 1, Side::Sell, 3, 101, Tif::Day, 0, StpMode::CancelBoth);
    send("sell 6 @ 102 (group 7)", 1, Side::Sell, 6, 102, Tif::Day, 0, StpMode::CancelNewest);
    send("own buy 10, STP decrement", 1, Side::Buy, 10, 102, Tif::Day, 0, StpMode::Decrement);
    const auto rep = ex::check_invariants(eng, 1);
    if (!rep.ok) throw std::runtime_error("act 2: invariant failed: " + rep.what);
}
}  // namespace

ActResult act_book(const Ctx& c) {
    banner("act 2: book");
    ActResult out;
    core::StateHasher h;
    order_type_walk();
    tif_and_stp_walk();
    const std::int64_t n = c.size(1'000'000, 50'000, 5'000);
    ex::flow::Coverage cov;
    const std::uint64_t t0 = qc::now_ns();
    const std::string why = ex::flow::run_diff_full(7, n, 256, &cov, ex::EngineConfig{1u << 16});
    const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
    std::printf("\nDIFF-COUNT %llu random commands (every order type) against the reference engine: %s, %llu events, %.1f s\n",
                static_cast<unsigned long long>(cov.commands), why.empty() ? "0 mismatches" : why.c_str(),
                static_cast<unsigned long long>(cov.events), secs);
    out.ok = why.empty();
    h.u64(cov.commands), h.u64(cov.events);
    std::printf("\n");
    if (ex::demo::run_scenario("auction") != 0) out.ok = false;
    out.digest = h.digest();
    return out;
}

ActResult act_wire(const Ctx& c) {
    banner("act 3: wire");
    ActResult out;
    std::vector<std::vector<std::byte>> step_msgs;
    std::vector<std::byte> all;  // [u16 length][message] ... for the throughput timing
    std::uint64_t messages = 0, packets = 0, mismatches = 0, bytes = 0;
    feed::L3BookBuilder book;
    feed::session::Session s(2026, [&](std::span<const std::byte> m) {
        step_msgs.emplace_back(m.begin(), m.end());
        all.insert(all.end(), m.begin(), m.end());
    });
    std::vector<std::byte> packet(65536);
    std::uint64_t next_seq = 1;
    auto deliver = [&] {
        for (std::size_t at = 0; at < step_msgs.size();) {
            const std::size_t count = std::min<std::size_t>(20, step_msgs.size() - at);
            std::vector<std::span<const std::byte>> views;
            for (std::size_t i = 0; i < count; ++i) views.emplace_back(step_msgs[at + i]);
            feed::MoldHeader hdr;
            std::memcpy(hdr.session, "MERIDIAN01", 10);
            hdr.seq = next_seq, hdr.count = static_cast<std::uint16_t>(count);
            const std::size_t len = feed::mold_encode(hdr, views, packet);
            feed::MoldHeader got;
            const auto res = feed::mold_decode({packet.data(), len}, got, [&](std::span<const std::byte> m) {
                if (feed::decode_one(m, book).err != feed::DecodeError::None) ++mismatches;
            });
            if (len == 0 || res.err != feed::DecodeError::None) ++mismatches;
            at += count, next_seq += count, messages += count, bytes += len, ++packets;
        }
        step_msgs.clear();
    };
    deliver();
    const std::int64_t steps = c.size(50'000, 5'000, 1'000);
    for (std::int64_t i = 0; i < steps; ++i) {
        s.step();
        deliver();
        if (!feed::session::compare_depth(s.engine, book).empty()) ++mismatches;
    }
    s.finish();
    deliver();
    const std::uint64_t he = feed::session::engine_visible_hash(s.engine), hr = feed::session::rebuilt_visible_hash(book);
    std::printf("engine -> ITCH -> %llu MoldUDP64 packets (%llu bytes, %llu messages) -> L3 book over %lld commands\n",
                static_cast<unsigned long long>(packets), static_cast<unsigned long long>(bytes),
                static_cast<unsigned long long>(messages), static_cast<long long>(steps));
    std::printf("depth compared after every command: %llu mismatches; visible book hash engine %016llx rebuilt %016llx\n",
                static_cast<unsigned long long>(mismatches), static_cast<unsigned long long>(he),
                static_cast<unsigned long long>(hr));
    // Decode throughput on this stream (messages back to back).
    feed::Handler null;
    std::uint64_t decoded = 0;
    const int reps = static_cast<int>(c.size(20, 3, 1));
    const std::uint64_t t0 = qc::now_ns();
    for (int r = 0; r < reps; ++r)
        for (std::size_t off = 0; off < all.size();) {
            const auto res = feed::decode_one({all.data() + off, all.size() - off}, null);
            if (res.consumed == 0) break;
            off += res.consumed, ++decoded;
        }
    const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
    std::printf("decode throughput on this stream: %.1f M msg/s (%llu messages, empty handler)\n",
                static_cast<double>(decoded) / secs * 1e-6, static_cast<unsigned long long>(decoded));
    out.ok = mismatches == 0 && he == hr && book.unknown_refs() == 0 && book.anomalies() == 0;
    core::StateHasher h;
    h.u64(messages), h.u64(he), h.u64(mismatches);
    out.digest = h.digest();
    return out;
}

namespace {
constexpr Ts kSec = 1'000'000'000;

struct Facts final : flow::CommandBoundarySink {
    const ex::Engine* eng = nullptr;
    Ts from = 0, next = 0;
    std::vector<double> mids, order_times[2];
    qc::RunningStats spread, depth[2][5];
    std::int64_t trades = 0, lots = 0;
    void on_event(const ex::Event& e) override {
        if (e.ts < from) return;
        if (e.kind == ex::Event::Kind::Trade) ++trades, lots += e.trade.qty;
        if (e.kind == ex::Event::Kind::Accepted)
            order_times[e.side == Side::Buy ? 0 : 1].push_back(static_cast<double>(e.ts - from) * 1e-9);
    }
    void on_command_end(Ts ts) override {
        if (ts < from || ts < next) return;
        next = ts + kSec;
        const ex::BookView b = eng->book(1);
        const Px bid = b.best_bid(), ask = b.best_ask();
        if (bid == kNoPx || ask == kNoPx) return;
        spread.add(static_cast<double>(ask - bid));
        mids.push_back(0.5 * static_cast<double>(bid + ask));
        for (int k = 0; k < 5; ++k) {
            depth[0][k].add(static_cast<double>(b.bid_qty_at(bid - 2 * k) + b.bid_qty_at(bid - 2 * k - 1)));
            depth[1][k].add(static_cast<double>(b.ask_qty_at(ask + 2 * k) + b.ask_qty_at(ask + 2 * k + 1)));
        }
    }
};

double autocorr(const std::vector<double>& x, int lag) {
    qc::RunningStats s;
    for (double v : x) s.add(v);
    double num = 0.0, den = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        den += (x[i] - s.mean()) * (x[i] - s.mean());
        if (i >= static_cast<std::size_t>(lag)) num += (x[i] - s.mean()) * (x[i - lag] - s.mean());
    }
    return den > 0 ? num / den : 0.0;
}
}  // namespace

ActResult act_sim(const Ctx& c) {
    banner("act 5: simulated market");
    const Ts burn = c.size(1800, 300, 120), run = c.size(3600, 600, 300);
    ex::Engine eng({1u << 16});
    flow::SimConfig cfg;
    cfg.seed = 5, cfg.horizon = (burn + run) * kSec, cfg.sym = flow::sim_symbol();
    flow::MarketSim sim(cfg, eng);
    sim.add_agent(std::make_unique<flow::LatentCrowd>(1, flow::LatentConfig{}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(2, flow::NoiseTakerConfig{}));
    Facts f;
    f.eng = &eng, f.from = burn * kSec;
    sim.add_sink(&f);
    sim.run_until(burn * kSec);
    flow::OfiAccumulator ofi(1, eng, kSec);
    sim.add_sink(&ofi);
    sim.run_until(cfg.horizon);

    std::printf("latent-liquidity crowd + noise takers, seed 5, %lld s after %lld s burn-in\n", static_cast<long long>(run),
                static_cast<long long>(burn));
    std::printf("trades %lld, volume %lld lots; spread %.2f ticks (sd %.2f)\n", static_cast<long long>(f.trades),
                static_cast<long long>(f.lots), f.spread.mean(), f.spread.stddev());
    std::printf("depth profile, mean lots per 2-tick band from the best quote (bid | ask):\n");
    for (int k = 0; k < 5; ++k)
        std::printf("  band %d-%d ticks: %8.1f | %8.1f\n", 2 * k, 2 * k + 1, f.depth[0][k].mean(), f.depth[1][k].mean());
    std::vector<double> ret;
    for (std::size_t i = 1; i < f.mids.size(); ++i) ret.push_back(f.mids[i] - f.mids[i - 1]);
    std::printf("1 s mid-change autocorrelation: lag1 %+.3f lag2 %+.3f lag5 %+.3f lag10 %+.3f\n", autocorr(ret, 1), autocorr(ret, 2),
                autocorr(ret, 5), autocorr(ret, 10));
    core::StateHasher h;
    h.u64(sim.state_hash()), h.i64(f.trades), h.i64(f.lots);
    const std::vector<std::vector<double>> times{f.order_times[0], f.order_times[1]};
    const auto fit = flow::hawkes_fit_em(times, static_cast<double>(run), 2, static_cast<int>(c.size(200, 50, 20)));
    const auto g = flow::branching_matrix(fit.p);
    std::printf("Hawkes fit of order arrivals (buy, sell; %zu + %zu events): branching [[%.3f %.3f][%.3f %.3f]], beta %.3g /s%s\n",
                times[0].size(), times[1].size(), g(0, 0), g(0, 1), g(1, 0), g(1, 1), fit.p.beta(0, 0),
                fit.converged ? "" : " (EM not converged)");
    const auto reg = flow::ofi_regress(ofi.samples());
    std::printf("OFI -> mid change (1 s buckets, n=%lld): beta %.4g ticks/lot, se %.2g, R2 %.3f (contemporaneous, not predictive)\n",
                static_cast<long long>(reg.n), reg.beta, reg.se, reg.r2);
    ActResult out;
    h.f64(reg.beta), h.f64(g(0, 0));
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
