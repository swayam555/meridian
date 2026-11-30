// mer_mm: market making against the latent liquidity crowd in SimVenue.
//   mer_mm --model=sym|as|glft [--seeds=20] [--seed0=1] [--gamma=0.1] [--horizon=60] [--max-inv=10] [--size=1]
//          [--halflife=300] [--sigma0=0.3] [--requote-ms=100] [--seconds=3600] [--burn=1800] [--A=..] [--k=..]
//          [--threads=4] [--out=FILE]
//   mer_mm --sweep=1 --models=sym,as,glft --gamma=0.03,0.1,0.3 --kscale=0.5,1,2 [--seeds=20] ...
// A and k (per second per resting order, per tick) are estimated with a depth probe on calibration seeds 101..104
// unless both are given. sigma is estimated online by the strategy. Single mode prints PnL +- se, sd(q), fill rate;
// sweep mode runs every (model, gamma, k scale) on the same seeds and prints the deflated Sharpe ratio of the best
// configuration and the PBO of the grid. Nothing is tuned: the grid and seeds are what the command line says.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

#include <qc/cli.hpp>
#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "meridian/mm/grid_stats.hpp"
#include "meridian/mm/mm_experiment.hpp"

using namespace meridian;
using namespace meridian::mm;

namespace {
using Model = MmConfig::Model;

const char* model_name(Model m) { return m == Model::Symmetric ? "symmetric" : m == Model::AvellanedaStoikov ? "as" : "glft"; }

Model parse_model(const std::string& s) {
    if (s == "sym" || s == "symmetric") return Model::Symmetric;
    if (s == "as") return Model::AvellanedaStoikov;
    if (s == "glft") return Model::Glft;
    throw std::invalid_argument("unknown model '" + s + "' (sym, as, glft)");
}

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    for (std::string t; std::getline(ss, t, ',');)
        if (!t.empty()) out.push_back(t);
    return out;
}

std::vector<double> doubles(const std::string& s) {
    std::vector<double> out;
    for (const std::string& t : split(s)) out.push_back(std::stod(t));
    if (out.empty()) throw std::invalid_argument("empty list");
    return out;
}

struct Common {
    int seeds;
    std::uint64_t seed0;
    double horizon, halflife, sigma0;
    int max_inv;
    Qty size;
    Ts requote_ns, burn_ns, run_ns;
    unsigned threads;
    double A, k;
    std::string out;
};

MmConfig make_cfg(const Common& c, Model m, double gamma, double kscale) {
    MmConfig cfg;
    cfg.model = m, cfg.gamma = gamma, cfg.max_inv = c.max_inv, cfg.size = c.size, cfg.requote_ns = c.requote_ns;
    cfg.sigma_est_halflife_s = c.halflife, cfg.k = c.k * kscale, cfg.A = c.A, cfg.horizon_s = c.horizon, cfg.sigma0 = c.sigma0;
    return cfg;
}

void calibrate(Common& c, const qc::Args& a) {
    if (a.has("A") && a.has("k")) {
        c.A = a.get_double("A", 0), c.k = a.get_double("k", 0);
        std::printf("A = %.4g /s, k = %.4g /tick (given)\n", c.A, c.k);
        return;
    }
    CalibrationSpec cs;
    cs.burn_ns = c.burn_ns, cs.run_ns = c.run_ns;
    const Calibration cal = calibrate_intensity(cs, c.threads);
    c.A = cal.fit.A, c.k = cal.fit.k;
    std::printf("calibration (depth probe, seeds 101-104, %lld s each): A = %.4g /s per resting order, k = %.4g /tick (se %.3g, %lld depths)\n",
                static_cast<long long>(c.run_ns / 1'000'000'000), c.A, c.k, cal.fit.se_k, static_cast<long long>(cal.fit.n));
    for (std::size_t d = 0; d < cal.pooled.size(); ++d) {
        const ProbeBucket& b = cal.pooled[d];
        if (b.orders > 0)
            std::printf("  depth %.2f ticks: %5.0f fills in %8.0f s -> %.4f /s\n", b.depth_sum / b.orders, b.fills, b.exposure_s,
                        b.exposure_s > 0 ? b.fills / b.exposure_s : 0.0);
    }
    if (a.has("A")) c.A = a.get_double("A", c.A);
    if (a.has("k")) c.k = a.get_double("k", c.k);
}

struct Row {
    Model model;
    double gamma, kscale;
    std::uint64_t seed;
    RunSummary r;
};

void write_csv(const std::string& path, const std::vector<Row>& rows) {
    if (path.empty()) return;
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) throw std::runtime_error("cannot write " + path);
    std::fprintf(f, "model,gamma,kscale,seed,pnl,sd_q,mean_abs_q,max_abs_q,fills,orders,modifies,post_only_rejects,unknown_order_rejects,markout_1s,markout_10s,sigma_final\n");
    for (const Row& w : rows)
        std::fprintf(f, "%s,%.6g,%.6g,%llu,%.9g,%.9g,%.9g,%lld,%lld,%lld,%lld,%lld,%lld,%.9g,%.9g,%.9g\n", model_name(w.model), w.gamma,
                     w.kscale, static_cast<unsigned long long>(w.seed), w.r.pnl, w.r.st.sd_q, w.r.st.mean_abs_q,
                     static_cast<long long>(w.r.st.max_abs_q), static_cast<long long>(w.r.fills), static_cast<long long>(w.r.st.orders),
                     static_cast<long long>(w.r.st.modifies), static_cast<long long>(w.r.st.post_only_rejects),
                     static_cast<long long>(w.r.st.unknown_order_rejects), w.r.st.markout_1s, w.r.st.markout_10s, w.r.st.sigma_final);
    std::fclose(f);
    std::printf("wrote %s (%zu rows)\n", path.c_str(), rows.size());
}

struct Agg {
    qc::RunningStats pnl, sd_q, abs_q, fills, mo1, mo10;
};

Agg aggregate(const std::vector<Row>& rows, std::size_t lo, std::size_t n) {
    Agg a;
    for (std::size_t i = lo; i < lo + n; ++i) {
        const RunSummary& r = rows[i].r;
        a.pnl.add(r.pnl), a.sd_q.add(r.st.sd_q), a.abs_q.add(r.st.mean_abs_q), a.fills.add(static_cast<double>(r.fills));
        a.mo1.add(r.st.markout_1s), a.mo10.add(r.st.markout_10s);
    }
    return a;
}

void print_header() {
    std::printf("%-10s %6s %6s | %16s | %14s | %8s | %8s | %7s | %7s | %7s\n", "model", "gamma", "kscale", "PnL +- se (ticks)", "sd(q) +- se",
                "mean|q|", "fills/h", "mo 1s", "mo 10s", "Sharpe");
}

void print_row(Model m, double gamma, double kscale, const Agg& a, double hours, double sharpe) {
    std::printf("%-10s %6.3g %6.3g | %8.1f +- %5.1f | %6.2f +- %4.2f | %8.2f | %8.1f | %7.3f | %7.3f | %7.3f\n", model_name(m), gamma, kscale,
                a.pnl.mean(), a.pnl.se(), a.sd_q.mean(), a.sd_q.se(), a.abs_q.mean(), a.fills.mean() / hours, a.mo1.mean(), a.mo10.mean(), sharpe);
}

// Per-sample equity increments of one run, in order.
std::vector<double> increments(const RunSummary& r) {
    std::vector<double> d;
    for (std::size_t i = 1; i < r.equity.size(); ++i) d.push_back(r.equity[i] - r.equity[i - 1]);
    return d;
}

int run(int argc, char** argv) {
    const qc::Args a(argc, argv, {"model", "models", "sweep", "seeds", "seed0", "gamma", "kscale", "horizon", "max-inv", "size", "halflife",
                                  "sigma0", "requote-ms", "seconds", "burn", "A", "k", "threads", "out", "zi"});
    Common c;
    c.seeds = static_cast<int>(a.get_int("seeds", 20));
    c.seed0 = a.get_u64("seed0", 1);
    c.horizon = a.get_double("horizon", 60.0), c.halflife = a.get_double("halflife", 300.0), c.sigma0 = a.get_double("sigma0", 0.3);
    c.max_inv = static_cast<int>(a.get_int("max-inv", 10)), c.size = a.get_int("size", 1);
    c.requote_ns = a.get_int("requote-ms", 100) * 1'000'000;
    c.burn_ns = a.get_int("burn", 1800) * 1'000'000'000LL, c.run_ns = a.get_int("seconds", 3600) * 1'000'000'000LL;
    c.threads = static_cast<unsigned>(a.get_int("threads", std::min(4u, qc::default_threads())));
    c.out = a.get_str("out", "");
    c.A = c.k = 0;
    if (c.seeds < 1 || c.threads < 1 || c.run_ns < 60'000'000'000LL) {
        std::fprintf(stderr, "usage: mer_mm --model=sym|as|glft | --sweep=1 --models=... [--seeds=N] [--gamma=a,b] [--kscale=a,b] ... (see the file header)\n");
        return 2;
    }
    const bool sweep = a.get_int("sweep", 0) != 0;
    std::vector<Model> models;
    for (const std::string& s : split(sweep ? a.get_str("models", "sym,as,glft") : a.get_str("model", "as"))) models.push_back(parse_model(s));
    const std::vector<double> gammas = doubles(a.get_str("gamma", sweep ? "0.03,0.1,0.3" : "0.1"));
    const std::vector<double> kscales = doubles(a.get_str("kscale", "1"));
    if (!sweep && (models.size() != 1 || gammas.size() != 1 || kscales.size() != 1)) throw std::invalid_argument("single mode takes one model, gamma and kscale");

    calibrate(c, a);
    struct Cfg {
        Model m;
        double gamma, kscale;
    };
    std::vector<Cfg> cfgs;
    for (Model m : models)
        for (double g : gammas)
            for (double ks : kscales) {
                cfgs.push_back({m, g, ks});
            }
    std::vector<RunSpec> specs;
    std::vector<Row> rows;
    for (const Cfg& f : cfgs)
        for (int s = 0; s < c.seeds; ++s) {
            RunSpec rs;
            rs.cfg = make_cfg(c, f.m, f.gamma, f.kscale);
            rs.seed = c.seed0 + static_cast<std::uint64_t>(s), rs.burn_ns = c.burn_ns, rs.run_ns = c.run_ns, rs.zi_market = a.get_int("zi", 0) != 0;
            specs.push_back(rs);
        }
    std::printf("%zu configurations x %d seeds = %zu runs of %lld s (burn-in %lld s), %u threads\n", cfgs.size(), c.seeds, specs.size(),
                static_cast<long long>(c.run_ns / 1'000'000'000), static_cast<long long>(c.burn_ns / 1'000'000'000), c.threads);
    const std::vector<RunSummary> res = run_mm_batch(specs, c.threads);
    for (std::size_t i = 0; i < specs.size(); ++i)
        rows.push_back({specs[i].cfg.model, specs[i].cfg.gamma, specs[i].cfg.k / c.k, specs[i].seed, res[i]});
    const double hours = static_cast<double>(c.run_ns) / 3.6e12;
    const std::size_t R = static_cast<std::size_t>(c.seeds);

    // per-configuration Sharpe of the per-sample (60 s) PnL increments pooled over seeds
    std::vector<std::vector<double>> series(cfgs.size());
    std::vector<SharpeStats> sh;
    for (std::size_t i = 0; i < cfgs.size(); ++i) {
        for (std::size_t s = 0; s < R; ++s) {
            const std::vector<double> d = increments(res[i * R + s]);
            series[i].insert(series[i].end(), d.begin(), d.end());
        }
        sh.push_back(sharpe_stats(series[i]));
    }
    print_header();
    for (std::size_t i = 0; i < cfgs.size(); ++i)
        print_row(cfgs[i].m, cfgs[i].gamma, cfgs[i].kscale, aggregate(rows, i * R, R), hours, sh[i].sr * std::sqrt(60.0));
    std::printf("(Sharpe column: per-hour, from %lld per-minute PnL increments pooled over seeds, iid assumed; A = %.4g /s, k = %.4g /tick)\n",
                static_cast<long long>(series[0].size()), c.A, c.k);

    if (!sweep) {
        write_csv(c.out, rows);
        return 0;
    }
    // paired comparison against the symmetric quoter with the same gamma and k (same seeds: common random numbers)
    for (std::size_t i = 0; i < cfgs.size(); ++i) {
        if (cfgs[i].m == Model::Symmetric) continue;
        for (std::size_t j = 0; j < cfgs.size(); ++j)
            if (cfgs[j].m == Model::Symmetric && cfgs[j].gamma == cfgs[i].gamma && cfgs[j].kscale == cfgs[i].kscale) {
                qc::RunningStats dp, dq;
                for (std::size_t s = 0; s < R; ++s)
                    dp.add(res[i * R + s].pnl - res[j * R + s].pnl), dq.add(res[i * R + s].st.sd_q - res[j * R + s].st.sd_q);
                std::printf("paired vs symmetric, %-5s gamma %-5.3g kscale %-4.3g: dPnL %+8.1f +- %5.1f   dsd(q) %+6.2f +- %4.2f\n", model_name(cfgs[i].m),
                            cfgs[i].gamma, cfgs[i].kscale, dp.mean(), dp.se(), dq.mean(), dq.se());
                break;
            }
    }
    if (cfgs.size() >= 2) {
        std::size_t best = 0;
        qc::RunningStats srs;
        for (std::size_t i = 0; i < cfgs.size(); ++i) {
            srs.add(sh[i].sr);
            if (sh[i].sr > sh[best].sr) best = i;
        }
        const double d = dsr(sh[best].sr, sh[best].n, sh[best].skew, sh[best].kurt, static_cast<std::int64_t>(cfgs.size()), srs.variance());
        std::printf("best by Sharpe: %s gamma %.3g kscale %.3g, per-minute SR %.4f (hourly %.3f); E[max SR | %zu trials, var %.3g] = %.4f; DSR = %.3f\n",
                    model_name(cfgs[best].m), cfgs[best].gamma, cfgs[best].kscale, sh[best].sr, sh[best].sr * std::sqrt(60.0), cfgs.size(),
                    srs.variance(), expected_max_sr(static_cast<std::int64_t>(cfgs.size()), srs.variance()), d);
        const PboOut p = pbo_cscv(series, 8);
        std::printf("PBO (CSCV, 8 blocks, %d splits, in-sample best Sharpe) = %.3f, P(OOS loss) = %.3f\n", p.splits, p.pbo, p.prob_loss);
    }
    write_csv(c.out, rows);
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_mm: %s\n", e.what());
        return 2;
    }
}
