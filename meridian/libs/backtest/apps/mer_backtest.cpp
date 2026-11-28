// mer_backtest --strategy=demo_mm_naive|demo_twap --venue=sim|replay [--queue=riskaverse|prob2|problog|l3]
//              [--seed=N] [--seconds=N] [--burn=N] [--itch=FILE] [--out=FILE] [--latency=const|lognormal]
// Runs a built-in strategy on a ZI market (sim) or on an ITCH file (replay; without --itch the file is first recorded
// from a simulated market of the same seed). Writes the equity curve to --out and prints the determinism hash.
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

#include <qc/cli.hpp>

#include "meridian/backtest/replay_venue.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/publisher.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/market_sim.hpp"

using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;

namespace {
constexpr Ts kSec = 1'000'000'000;

void add_crowd(flow::MarketSim& sim) {
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
}

class Tap final : public flow::CommandBoundarySink {
  public:
    Tap(const std::string& path, const std::vector<ex::SymbolSpec>& syms)
        : w_(path), pub_(syms, [this](std::span<const std::byte> m) { w_.write(m); }) {}
    void on_event(const ex::Event& e) override { pub_.on_event(e); }
    void on_command_end(Ts) override { pub_.end_of_command(); }
    void flush() { pub_.end_of_command(), w_.flush(); }

  private:
    feed::ItchFileWriter w_;
    feed::ItchPublisher pub_;
};

std::unique_ptr<bt::Strategy> make_strategy(const std::string& name) {
    if (name == "demo_mm_naive") return bt::make_demo_mm_naive({}, 1);
    if (name == "demo_twap") return bt::make_demo_twap({}, 1);
    throw std::invalid_argument("unknown --strategy (demo_mm_naive, demo_twap)");
}

bt::QueueModelConfig queue_config(const std::string& q) {
    if (q == "riskaverse") return {bt::QueueModelKind::RiskAverse, 2.0};
    if (q == "prob2") return {bt::QueueModelKind::ProbPower, 2.0};
    if (q == "problog") return {bt::QueueModelKind::ProbLog, 2.0};
    if (q == "l3") return {bt::QueueModelKind::L3Fifo, 2.0};
    throw std::invalid_argument("unknown --queue (riskaverse, prob2, problog, l3)");
}

int run(int argc, char** argv) {
    const qc::Args args(argc, argv, {"strategy", "venue", "queue", "seed", "seconds", "burn", "itch", "out", "latency"});
    const std::string strat = args.get_str("strategy", "demo_mm_naive"), venue = args.get_str("venue", "sim");
    const std::uint64_t seed = args.get_u64("seed", 1);
    const Ts seconds = args.get_int("seconds", 600), burn = args.get_int("burn", 60);
    const std::string out = args.get_str("out", "mer_backtest_equity.csv");
    if (seconds < 1 || burn < 0 || (venue != "sim" && venue != "replay")) {
        std::fprintf(stderr, "usage: mer_backtest [--strategy=demo_mm_naive|demo_twap] [--venue=sim|replay] "
                             "[--queue=riskaverse|prob2|problog|l3] [--seed=N] [--seconds=N] [--burn=N] [--itch=FILE] "
                             "[--out=FILE] [--latency=const|lognormal]\n");
        return 2;
    }
    bt::RunConfig cfg;
    cfg.seed = seed, cfg.start = burn * kSec, cfg.end = (burn + seconds) * kSec;
    cfg.fees.maker_micro_per_lot = -2, cfg.fees.taker_micro_per_lot = 30;
    const std::unique_ptr<bt::LatencyModel> lat = args.get_str("latency", "lognormal") == "const"
        ? bt::constant_latency(100'000, 50'000, 50'000)
        : bt::lognormal_latency(100'000, 0.4, 50'000, 0.3, 20'000);
    auto s = make_strategy(strat);

    bt::BacktestResult r;
    if (venue == "sim") {
        ex::Engine eng({1u << 16});
        flow::SimConfig sc;
        sc.seed = seed, sc.horizon = cfg.end, sc.sym = flow::sim_symbol();
        flow::MarketSim sim(sc, eng);
        add_crowd(sim);
        r = bt::run_sim(cfg, sim, eng, 1, *s, *lat);
    } else {
        std::string itch = args.get_str("itch", "");
        if (itch.empty()) {
            itch = "mer_backtest_" + std::to_string(seed) + ".itch";
            ex::Engine eng({1u << 16});
            flow::SimConfig sc;
            sc.seed = seed, sc.horizon = cfg.end, sc.sym = flow::sim_symbol();
            flow::MarketSim sim(sc, eng);
            add_crowd(sim);
            Tap tap(itch, {sc.sym});
            sim.add_sink(&tap);
            sim.run_until(cfg.end);
            tap.flush();
            std::printf("recorded %s\n", itch.c_str());
        }
        r = bt::run_replay(cfg, itch, 2, *s, *lat, queue_config(args.get_str("queue", "l3")));
    }
    std::FILE* f = std::fopen(out.c_str(), "w");
    if (!f) throw std::runtime_error("cannot write " + out);
    std::fprintf(f, "ts_ns,equity\n");
    for (const auto& [t, e] : r.equity) std::fprintf(f, "%lld,%.9f\n", static_cast<long long>(t), e);
    std::fclose(f);
    std::printf("strategy=%s venue=%s seed=%llu orders=%lld cancels=%lld rejects=%lld fills=%zu max_pos=%lld pnl=%.6f\n",
                strat.c_str(), venue.c_str(), static_cast<unsigned long long>(seed), static_cast<long long>(r.orders_sent),
                static_cast<long long>(r.cancels), static_cast<long long>(r.rejects), r.fills.size(),
                static_cast<long long>(r.max_abs_position), r.final_pnl);
    std::printf("equity curve: %s (%zu points)\nhash: %016llx\n", out.c_str(), r.equity.size(),
                static_cast<unsigned long long>(r.hash));
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_backtest: %s\n", e.what());
        return 2;
    }
}
