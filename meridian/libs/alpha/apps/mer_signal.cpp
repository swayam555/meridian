// mer_signal [--seed=1] [--train_seconds=3600] [--test_seconds=3600] [--horizon=10] [--bucket_ms=1000] [--cv=5]
//            [--out=mer_signal_grid.csv]
// The full research pipeline on simulated order flow: events -> OFI / imbalance / microprice features -> triple-barrier labels
// -> purged-CV AUC of logistic, ridge and GBT -> a 12-config backtest grid on a fresh market -> DSR and PBO. Taker orders
// pay the spread, so edges that look fine as AUC rarely survive; no result claims real-market alpha.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

#include <qc/cli.hpp>
#include <qc/csv.hpp>

#include "meridian/alpha/signal_strategy.hpp"
#include "meridian/backtest/latency.hpp"
#include "meridian/backtest/sim_venue.hpp"
#include "meridian/backtest/sweep.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"
#include "meridian/flow/agents.hpp"

using namespace meridian;
namespace bt = meridian::backtest;
namespace ex = meridian::exchange;

namespace {
constexpr Ts kSec = 1'000'000'000;
void add_crowd(flow::MarketSim& sim) {
    for (std::uint32_t i = 1; i <= 3; ++i) sim.add_agent(std::make_unique<flow::ZiAgent>(i, flow::ZiConfig{2.0, 0.4, 0.1, 10, 1}));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(10, flow::NoiseTakerConfig{0.3, 1, 3, 0.5, 1.0, 0.5}));
}
flow::SimConfig sim_cfg(std::uint64_t seed, Ts horizon) {
    flow::SimConfig c;
    c.seed = seed, c.horizon = horizon, c.sym = flow::sim_symbol(1, 10'000);
    return c;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"seed", "train_seconds", "test_seconds", "horizon", "bucket_ms", "cv", "out"});
        const std::uint64_t seed = a.get_u64("seed", 1);
        const Ts train_h = a.get_int("train_seconds", 3600) * kSec, test_h = a.get_int("test_seconds", 3600) * kSec;
        const int h = static_cast<int>(a.get_int("horizon", 10));
        const Ts bucket = a.get_int("bucket_ms", 1000) * 1'000'000;

        ex::Engine eng(ex::EngineConfig{1u << 15});
        flow::MarketSim sim(sim_cfg(seed * 2, train_h), eng);
        add_crowd(sim);
        ex::VectorSink sink;
        sim.add_sink(&sink);
        sim.run_until(train_h);
        const auto fs = alpha::build_feature_set(sink.events, sim.config().sym, bucket);
        double ss = 0.0;
        for (std::size_t t = static_cast<std::size_t>(h); t < fs.mid.size(); ++t) ss += std::pow(fs.mid[t] - fs.mid[t - static_cast<std::size_t>(h)], 2);
        const double barrier = std::max(1.0, std::sqrt(ss / static_cast<double>(fs.mid.size() - static_cast<std::size_t>(h))));
        const auto ts = alpha::make_training_set(fs, barrier, h);
        std::printf("features: %zu rows, %d labelled (barrier %.2f ticks, horizon %d rows)\n", fs.rows.size(), ts.X.rows, barrier, h);

        const double thr[4] = {0.02, 0.05, 0.08, 0.12};
        const char* names[3] = {"logistic", "ridge", "gbt"};
        std::vector<alpha::SignalConfig> cfg(12);
        std::shared_ptr<const alpha::SignalModel> models[3];
        for (int i = 0; i < 12; ++i) {
            auto& c = cfg[static_cast<std::size_t>(i)];
            c.model = static_cast<alpha::SignalConfig::Model>(i / 4);
            c.threshold = thr[i % 4], c.horizon_events = h, c.bucket = bucket, c.gbt.n_trees = 60, c.gbt.max_depth = 3;
            c.gbt.min_child = 30, c.gbt.eta = 0.1;
        }
        double auc[3];
        for (int m = 0; m < 3; ++m) {
            models[m] = alpha::train_signal_model(ts, cfg[static_cast<std::size_t>(4 * m)]);
            auc[m] = alpha::purged_cv_auc(ts, cfg[static_cast<std::size_t>(4 * m)], static_cast<int>(a.get_int("cv", 5)), 0.01);
            std::printf("%-8s purged-CV AUC %.3f\n", names[m], auc[m]);
        }
        const auto results = bt::sweep(12, 4, [&](std::int64_t i) {
            ex::Engine e(ex::EngineConfig{1u << 15});
            flow::MarketSim s(sim_cfg(seed * 2 + 1, test_h), e);
            add_crowd(s);
            auto strat = alpha::make_signal_strategy(cfg[static_cast<std::size_t>(i)], 1, models[i / 4]);
            auto lat = bt::constant_latency(2'000'000, 1'000'000, 1'000'000);
            bt::RunConfig rc;
            rc.seed = seed, rc.start = 0, rc.end = test_h, rc.equity_sample_ns = 10 * kSec;
            return bt::run_sim(rc, s, e, 1, *strat, *lat);
        });
        const std::size_t T = results[0].equity.size() - 1;
        numerics::Mat perf(static_cast<int>(T), 12);
        std::vector<double> sr(12);
        qc::CsvWriter csv(a.get_str("out", "mer_signal_grid.csv"), {"config", "model", "threshold", "sharpe_per_sample", "final_pnl", "fills", "auc"});
        for (int i = 0; i < 12; ++i) {
            std::vector<double> col(T);
            for (std::size_t t = 0; t < T; ++t) col[t] = perf(static_cast<int>(t), i) = results[static_cast<std::size_t>(i)].equity[t + 1].second - results[static_cast<std::size_t>(i)].equity[t].second;
            sr[static_cast<std::size_t>(i)] = eval::sharpe_stats(col).sr;
            const auto& r = results[static_cast<std::size_t>(i)];
            std::printf("config %2d %-8s thr %.2f  SR/sample %+.4f  pnl %+9.1f  fills %zu\n", i, names[i / 4], thr[i % 4], sr[static_cast<std::size_t>(i)], r.final_pnl, r.fills.size());
            csv.row({static_cast<std::int64_t>(i), std::string(names[i / 4]), thr[i % 4], sr[static_cast<std::size_t>(i)], r.final_pnl, static_cast<std::int64_t>(r.fills.size()), auc[i / 4]});
        }
        double mean = 0.0, var = 0.0;
        for (double s : sr) mean += s / 12.0;
        for (double s : sr) var += (s - mean) * (s - mean) / 11.0;
        const int best = static_cast<int>(std::max_element(sr.begin(), sr.end()) - sr.begin());
        std::vector<double> col(T);
        for (std::size_t t = 0; t < T; ++t) col[t] = perf(static_cast<int>(t), best);
        const auto st = eval::sharpe_stats(col);
        std::printf("best config %d: DSR %.3f over 12 trials (var of SR %.2e), PBO %.3f\n", best, eval::dsr(st.sr, st.n, st.skew, st.kurt, 12, var), var, eval::pbo_cscv(perf, 10).pbo);
        std::printf("hash: %016llx\n", static_cast<unsigned long long>(results[static_cast<std::size_t>(best)].hash));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_signal: %s\n", e.what());
        return 2;
    }
}
