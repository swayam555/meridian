// mer_flow_sim [--kind=latent|zi] [--seed=N] [--seconds=N] [--burn=N] [--bucket-ms=N]
// Runs a simulated market and prints volume, spread, depth, the OFI regression and the microprice adjustment.
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

#include <qc/cli.hpp>
#include <qc/stats.hpp>

#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/flow/microprice.hpp"
#include "meridian/flow/ofi.hpp"

using namespace meridian;
using namespace meridian::flow;
namespace ex = meridian::exchange;

namespace {
constexpr Ts kSec = 1'000'000'000;

struct Stats final : CommandBoundarySink {
    const ex::Engine* eng = nullptr;
    std::int64_t trades = 0, lots = 0;
    Ts next = 0, from = 0;
    qc::RunningStats spread, touch;
    void on_event(const ex::Event& e) override {
        if (e.kind == ex::Event::Kind::Trade && e.ts >= from) ++trades, lots += e.trade.qty;
    }
    // Spread and touch depth sampled once per simulated second after the burn-in.
    void on_command_end(Ts ts) override {
        if (ts < from || ts < next) return;
        next = ts + kSec;
        const ex::BookView b = eng->book(1);
        const Px bid = b.best_bid(), ask = b.best_ask();
        if (bid == kNoPx || ask == kNoPx) return;
        spread.add(static_cast<double>(ask - bid));
        touch.add(0.5 * static_cast<double>(b.bid_qty_at(bid) + b.ask_qty_at(ask)));
    }
};

int run(int argc, char** argv) {
    const qc::Args args(argc, argv, {"kind", "seed", "seconds", "burn", "bucket-ms"});
    const std::string kind = args.get_str("kind", "latent");
    const Ts seconds = args.get_int("seconds", 3600);
    const Ts burn = args.get_int("burn", kind == "latent" ? 1800 : 60);
    const Ts bucket = args.get_int("bucket-ms", 1000) * 1'000'000;
    if (seconds < 1 || burn < 0 || (kind != "latent" && kind != "zi")) {
        std::fprintf(stderr, "usage: mer_flow_sim [--kind=latent|zi] [--seed=N] [--seconds=N] [--burn=N]\n");
        return 2;
    }
    ex::Engine eng({1u << 16});
    SimConfig cfg;
    cfg.seed = args.get_u64("seed", 1);
    cfg.horizon = (burn + seconds) * kSec;
    cfg.sym = sim_symbol();
    MarketSim sim(cfg, eng);
    if (kind == "latent") {
        sim.add_agent(std::make_unique<LatentCrowd>(1, LatentConfig{}));
        sim.add_agent(std::make_unique<NoiseTaker>(2, NoiseTakerConfig{}));
    } else {
        sim.add_agent(std::make_unique<ZiAgent>(1, ZiConfig{}));
    }
    Stats st;
    st.eng = &eng;
    st.from = burn * kSec;
    sim.add_sink(&st);
    sim.run_until(burn * kSec);
    OfiAccumulator ofi(1, eng, bucket);
    QuoteRecorder quotes(1, eng);
    sim.add_sink(&ofi);
    sim.add_sink(&quotes);
    sim.run_until(cfg.horizon);

    std::printf("%s market, seed %llu: %lld s after %lld s burn-in\n", kind.c_str(),
                static_cast<unsigned long long>(cfg.seed), static_cast<long long>(seconds), static_cast<long long>(burn));
    std::printf("commands %llu, events %llu, state hash %016llx\n", static_cast<unsigned long long>(sim.commands()),
                static_cast<unsigned long long>(sim.events()), static_cast<unsigned long long>(sim.state_hash()));
    std::printf("trades %lld, volume %lld lots (%.0f lots/h)\n", static_cast<long long>(st.trades),
                static_cast<long long>(st.lots), static_cast<double>(st.lots) * 3600.0 / static_cast<double>(seconds));
    std::printf("spread %.2f ticks (sd %.2f), touch depth %.1f lots\n", st.spread.mean(), st.spread.stddev(),
                st.touch.mean());
    const auto samples = ofi.samples();
    const OfiRegression r = ofi_regress(samples);
    qc::RunningStats dm, depth;
    for (const auto& s : samples) dm.add(s.dmid_ticks), depth.add(s.depth);
    std::printf("OFI regression (%lld buckets): beta %.5g ticks/lot, se %.3g, R2 %.3f (1/(2 depth) = %.5g)\n",
                static_cast<long long>(r.n), r.beta, r.se, r.r2, depth.mean() > 0 ? 0.5 / depth.mean() : 0.0);
    std::printf("mid change sd per bucket %.3f ticks\n", dm.stddev());
    if (quotes.imbalance.size() > 1000) {
        const MicropriceModel m = microprice_fit(quotes.imbalance, quotes.spread, quotes.next_mid_change, 10, 2, 40);
        std::printf("microprice - mid at spread 1 (%zu quote changes):\n", quotes.imbalance.size());
        for (int i = 0; i < m.n_imb; ++i) {
            const double x = -1.0 + (2.0 * i + 1.0) / m.n_imb;
            std::printf("  imbalance %+.1f  %+.4f ticks\n", x, microprice(m, 0.0, x, 1));
        }
    }
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_flow_sim: %s\n", e.what());
        return 2;
    }
}
