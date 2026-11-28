// Pre-registered metaorder impact experiment. See impact_experiment.hpp and kPreRegistration below.
#include "meridian/exec/impact_experiment.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>
#include <stdexcept>

#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/exec/schedules.hpp"
#include "meridian/flow/agents.hpp"
#include "meridian/flow/latent.hpp"
#include "meridian/flow/market_sim.hpp"
#include "meridian/numerics/optim.hpp"

namespace meridian::exec {
namespace {
constexpr Ts kSec = 1'000'000'000;
constexpr std::uint32_t kMetaOwner = 900;

// Declared before any run of this experiment (and before the crowd parameters were looked at again).
constexpr const char* kPreRegistration =
    "PRE-REGISTRATION (fixed before running; parameters are never re-tuned after seeing the result)\n"
    "Market: flow::MarketSim, LatentCrowd (flow defaults) + NoiseTaker (flow defaults), symbol sim_symbol().\n"
    "Per seed: a no-metaorder burn-in of burn_s (3600 s) measures V = lots traded in it. The mid is sampled every\n"
    "duration_s (120 s) in the burn-in; sigma = sqrt(mean squared mid change over one duration), pooled over all seeds.\n"
    "Metaorder: BUY of Q = round(f V) lots, f in {0.0025,0.005,0.01,0.02,0.04,0.08}, as `slices` (60) market IOC\n"
    "children at equal times over duration_s, injected into the simulator. 200 independent seeds per size; the same\n"
    "200 seeds are used for every size, so a seed's burn-in is identical for all sizes and for its control.\n"
    "Impact I = (mid_end - mid_start) / sigma with mid_end taken at the end of the duration. PRIMARY estimator: paired,\n"
    "I_paired = I - I_control, where the control is the same seed without a metaorder (it removes the common\n"
    "fundamental path and crowd noise; the unpaired I is reported as a sensitivity). Bucket means over seeds; delta =\n"
    "OLS slope of log(mean I) on log(Q/V) over the buckets with a positive mean (nominal Q/V). 95% CI and the\n"
    "standard error from an iid bootstrap over seeds (2000 replicates; a stationary bootstrap with mean block 1,\n"
    "since independent seeds have no serial dependence), resampling whole seeds across all sizes. Decay: paired impact\n"
    "at end + 2 duration over paired impact at the end, at the largest size.\n"
    "Outcomes: CI includes 1 -> 'linear impact (sqrt law not reproduced)'. CI excludes 1 and delta in [0.4, 0.7] ->\n"
    "'square-root-like concave impact reproduced in simulation'. CI excludes 1, delta in (0.7, 1) -> 'concave but\n"
    "steeper than sqrt'. CI excludes 1, delta < 0.4 -> 'concave and shallower than sqrt'. delta > 1 with the CI\n"
    "excluding 1 -> 'convex'. Any of them is shipped. The pass band for the sqrt claim is delta in [0.4, 0.7].\n"
    "Secondary (added after one 60-seed reduced-design run, before the full run; never used for the outcome): a\n"
    "least-squares power law on all bucket means (no positivity needed, so no selection effect), with its bootstrap CI.\n"
    "Prior from flow's WP-11 smoke (48 seeds, same crowd): impact ratio 2.45 for 4x size (linear 4, sqrt 2).\n";

struct Cfg {
    std::vector<double> sizes{0.0025, 0.005, 0.01, 0.02, 0.04, 0.08};
    std::int64_t seeds = 200, seed0 = 1;
    Ts burn = 3600 * kSec, duration = 120 * kSec;
    int slices = 60, boot_reps = 2000;
    std::uint64_t boot_seed = 777;
    flow::LatentConfig latent;
    flow::NoiseTakerConfig noise;
};

std::vector<double> parse_list(const std::string& s) {
    std::vector<double> out;
    std::istringstream is(s);
    for (std::string tok; std::getline(is, tok, ',');) out.push_back(std::stod(tok));
    if (out.empty()) throw std::invalid_argument("impact: empty sizes list");
    return out;
}

Cfg parse(const core::Config& c) {
    Cfg g;
    if (c.has("sizes")) g.sizes = parse_list(c.str("sizes", ""));
    g.seeds = c.i64("seeds", g.seeds), g.seed0 = c.i64("seed0", g.seed0);
    g.burn = static_cast<Ts>(c.f64("burn_s", 3600.0) * 1e9), g.duration = static_cast<Ts>(c.f64("duration_s", 120.0) * 1e9);
    g.slices = static_cast<int>(c.i64("slices", g.slices)), g.boot_reps = static_cast<int>(c.i64("boot_reps", g.boot_reps));
    g.boot_seed = static_cast<std::uint64_t>(c.i64("boot_seed", static_cast<std::int64_t>(g.boot_seed)));
    g.latent.density_slope = c.f64("density_slope", g.latent.density_slope);
    g.latent.reveal_ticks = c.f64("reveal_ticks", g.latent.reveal_ticks);
    g.latent.refresh_rate = c.f64("refresh_rate", g.latent.refresh_rate);
    g.latent.fundamental_vol_ticks_per_sqrt_s = c.f64("fund_vol", g.latent.fundamental_vol_ticks_per_sqrt_s);
    g.latent.unit = c.i64("unit", g.latent.unit);
    g.latent.max_ticks = static_cast<int>(c.i64("max_ticks", g.latent.max_ticks));
    g.noise.rate = c.f64("noise_rate", g.noise.rate);
    if (g.seeds < 3 || g.slices < 1 || g.duration < kSec || g.burn < g.duration || g.boot_reps < 0)
        throw std::invalid_argument("impact: need seeds >= 3, slices >= 1, duration >= 1 s, burn >= duration");
    for (double f : g.sizes)
        if (!(f > 0.0)) throw std::invalid_argument("impact: sizes must be > 0");
    return g;
}

struct CountSink final : exchange::EventSink {
    std::int64_t market = 0, own = 0;
    void on_event(const exchange::Event& e) override {
        if (e.kind != exchange::Event::Kind::Trade) return;
        (e.trade.taker_owner == kMetaOwner ? own : market) += e.trade.qty;
    }
};

struct TaskOut {
    ImpactRow row{};
    std::vector<double> window_changes;  // control only
};

TaskOut run_task(const Cfg& g, std::int64_t seed_index, int size_index) {
    exchange::Engine eng({1u << 16});
    flow::SimConfig sc;
    sc.seed = static_cast<std::uint64_t>(g.seed0 + seed_index);
    sc.horizon = g.burn + 3 * g.duration, sc.sym = flow::sim_symbol();
    flow::MarketSim sim(sc, eng);
    sim.add_agent(std::make_unique<flow::LatentCrowd>(1, g.latent));
    sim.add_agent(std::make_unique<flow::NoiseTaker>(2, g.noise));
    CountSink count;
    sim.add_sink(&count);
    double last_mid = static_cast<double>(sim.fundamental());
    auto mid = [&] {
        const auto b = eng.book(1);
        if (b.best_bid() != kNoPx && b.best_ask() != kNoPx) last_mid = 0.5 * static_cast<double>(b.best_bid() + b.best_ask());
        return last_mid;
    };
    TaskOut out;
    double prev = 0.0;
    const std::int64_t windows = g.burn / g.duration;
    for (std::int64_t k = 1; k <= windows; ++k) {
        sim.run_until(k * g.duration);
        const double m = mid();
        if (k > 1) out.window_changes.push_back(m - prev);
        prev = m;
    }
    sim.run_until(g.burn);
    ImpactRow& r = out.row;
    r.seed = seed_index, r.size_index = size_index, r.q_over_v = size_index < 0 ? 0.0 : g.sizes[static_cast<std::size_t>(size_index)];
    r.volume = static_cast<double>(count.market);
    r.mid_start = mid();
    if (size_index >= 0) {
        r.q_lots = static_cast<Qty>(std::llround(r.q_over_v * r.volume));
        const std::vector<Qty> child = twap_slices(std::max<Qty>(r.q_lots, 0), g.slices);
        for (int k = 0; k < g.slices; ++k) {
            if (child[static_cast<std::size_t>(k)] == 0) continue;
            exchange::Command c = flow::market_order(1, Side::Buy, child[static_cast<std::size_t>(k)]);
            c.ts = g.burn + g.duration * k / g.slices, c.n.owner = kMetaOwner;
            sim.inject(c);
        }
    }
    sim.run_until(g.burn + g.duration);
    r.mid_end = mid();
    sim.run_until(g.burn + 3 * g.duration);
    r.mid_post = mid();
    r.filled = count.own;
    if (size_index >= 0) out.window_changes.clear();  // identical to the control's
    return out;
}

struct Fit {
    double slope = std::nan(""), se = std::nan(""), r2 = std::nan("");
    int used = 0;
};
Fit fit_loglog(const std::vector<double>& q, const std::vector<double>& mean) {
    std::vector<double> x, y;
    for (std::size_t s = 0; s < q.size(); ++s)
        if (mean[s] > 0.0) x.push_back(std::log(q[s])), y.push_back(std::log(mean[s]));
    Fit f;
    f.used = static_cast<int>(x.size());
    if (x.size() < 3) return f;
    const qc::OlsResult o = qc::ols(x, y);
    f.slope = o.slope, f.se = o.se_slope, f.r2 = o.r2;
    return f;
}

// Secondary estimator (added after a 60-seed reduced run showed several non-positive small-size buckets, before the
// full run): delta of the power law m_s = a q_s^delta by unweighted least squares on ALL bucket means (a closed form
// for each delta, delta found by Brent on [0.05, 2.5]). It needs no positive buckets, so it has no selection effect.
double nls_exponent(const std::vector<double>& q, const std::vector<double>& m) {
    auto sse = [&](double d) {
        double num = 0.0, den = 0.0;
        for (std::size_t s = 0; s < q.size(); ++s) num += m[s] * std::pow(q[s], d), den += std::pow(q[s], 2.0 * d);
        const double a = num / den;
        double e = 0.0;
        for (std::size_t s = 0; s < q.size(); ++s) e += (m[s] - a * std::pow(q[s], d)) * (m[s] - a * std::pow(q[s], d));
        return e;
    };
    return numerics::brent_min(sse, 0.05, 2.5, 1e-9).x;
}

double quantile_sorted(const std::vector<double>& v, double p) {
    const double pos = p * static_cast<double>(v.size() - 1);
    const auto lo = static_cast<std::size_t>(pos);
    const std::size_t hi = std::min(lo + 1, v.size() - 1);
    return v[lo] + (pos - static_cast<double>(lo)) * (v[hi] - v[lo]);
}

struct Boot {
    double lo = std::nan(""), hi = std::nan(""), se = std::nan("");
    int failed = 0;
};
Boot summarise(const std::vector<double>& est) {
    Boot b;
    std::vector<double> ok;
    qc::RunningStats st;
    for (double e : est) {
        if (std::isfinite(e)) ok.push_back(e), st.add(e);
        else ++b.failed;
    }
    if (ok.size() < 20) return b;
    std::sort(ok.begin(), ok.end());
    b.lo = quantile_sorted(ok, 0.025), b.hi = quantile_sorted(ok, 0.975), b.se = st.stddev();
    return b;
}
struct Boots {
    Boot loglog, nls;
};
// vals[s][i]: impact of seed i at size s. Resamples whole seeds (same draw for every size).
Boots bootstrap(const Cfg& g, const std::vector<std::vector<double>>& vals, std::uint64_t stream0, unsigned threads) {
    const auto n = static_cast<std::int64_t>(vals[0].size());
    std::vector<double> est(static_cast<std::size_t>(g.boot_reps), std::nan("")), est_nls = est;
    qc::parallel_blocks(g.boot_reps, threads, [&](std::int64_t rep) {
        qc::RngStream rng = core::make_stream(g.boot_seed, stream0 + static_cast<std::uint64_t>(rep), core::RngPurpose::Bootstrap);
        std::vector<std::int64_t> idx(static_cast<std::size_t>(n));
        for (auto& i : idx) i = rng.uniform_int(0, n - 1);
        std::vector<double> mean(vals.size(), 0.0);
        for (std::size_t s = 0; s < vals.size(); ++s) {
            for (std::int64_t i : idx) mean[s] += vals[s][static_cast<std::size_t>(i)];
            mean[s] /= static_cast<double>(n);
        }
        est[static_cast<std::size_t>(rep)] = fit_loglog(g.sizes, mean).slope;
        est_nls[static_cast<std::size_t>(rep)] = nls_exponent(g.sizes, mean);
    });
    return {summarise(est), summarise(est_nls)};
}

std::vector<ImpactPoint> make_curve(const Cfg& g, const std::vector<std::vector<double>>& vals) {
    std::vector<ImpactPoint> c;
    for (std::size_t s = 0; s < vals.size(); ++s) {
        qc::RunningStats st;
        for (double v : vals[s]) st.add(v);
        c.push_back({g.sizes[s], st.mean(), st.se(), st.n()});
    }
    return c;
}
std::vector<double> means_of(const std::vector<ImpactPoint>& c) {
    std::vector<double> m;
    for (const ImpactPoint& p : c) m.push_back(p.impact_over_sigma);
    return m;
}

std::string header_text(const Cfg& g) {
    std::ostringstream h;
    h << "# meridian exec impact experiment (WP-17)\n";
    h << "# sizes=";
    for (std::size_t i = 0; i < g.sizes.size(); ++i) h << (i ? "," : "") << g.sizes[i];
    h << "\n# seeds=" << g.seeds << " seed0=" << g.seed0 << " burn_s=" << g.burn / kSec << " duration_s=" << g.duration / kSec
      << " slices=" << g.slices << " boot_reps=" << g.boot_reps << " boot_seed=" << g.boot_seed << "\n";
    h << "# latent: density_slope=" << g.latent.density_slope << " reveal_ticks=" << g.latent.reveal_ticks
      << " cancel_rate=" << g.latent.cancel_rate << " refresh_rate=" << g.latent.refresh_rate
      << " fund_vol=" << g.latent.fundamental_vol_ticks_per_sqrt_s << " unit=" << g.latent.unit
      << " max_ticks=" << g.latent.max_ticks << " wake_ns=" << g.latent.wake_ns << "\n";
    h << "# noise_taker: rate=" << g.noise.rate << " min_size=" << g.noise.min_size << " max_size=" << g.noise.max_size
      << " branching=" << g.noise.branching << " buy_prob=" << g.noise.buy_prob << "\n";
    return h.str();
}
}  // namespace

const char* impact_pre_registration() { return kPreRegistration; }

std::string classify_impact(double d, double lo, double hi) {
    if (!std::isfinite(d) || !std::isfinite(lo) || !std::isfinite(hi)) return "undetermined (non-finite fit)";
    if (lo <= 1.0 && hi >= 1.0) return "linear impact (sqrt law not reproduced)";
    if (lo > 1.0) return "convex impact (delta > 1, CI excludes 1)";
    if (d >= 0.4 && d <= 0.7) return "square-root-like concave impact reproduced in simulation";
    if (d > 0.7) return "concave but steeper than sqrt";
    return "concave and shallower than sqrt (delta < 0.4)";
}

ImpactExperiment run_impact_experiment(const core::Config& config, unsigned threads) {
    const Cfg g = parse(config);
    const auto ns = static_cast<std::int64_t>(g.sizes.size());
    const std::int64_t per_seed = ns + 1, tasks = g.seeds * per_seed;
    std::vector<TaskOut> out(static_cast<std::size_t>(tasks));
    qc::parallel_blocks(tasks, threads, [&](std::int64_t t) {
        out[static_cast<std::size_t>(t)] = run_task(g, t / per_seed, static_cast<int>(t % per_seed) - 1);
    });

    ImpactExperiment r;
    r.header = header_text(g);
    r.boot_reps = g.boot_reps;
    double sq = 0.0, vol = 0.0;
    std::int64_t nw = 0;
    for (std::int64_t i = 0; i < g.seeds; ++i) {
        const TaskOut& ctl = out[static_cast<std::size_t>(i * per_seed)];
        for (double d : ctl.window_changes) sq += d * d, ++nw;
        vol += ctl.row.volume;
    }
    r.sigma_ticks = std::sqrt(sq / static_cast<double>(std::max<std::int64_t>(nw, 1)));
    r.volume_mean = vol / static_cast<double>(g.seeds);
    if (!(r.sigma_ticks > 0.0)) throw std::runtime_error("impact: the burn-in mid never moved (sigma = 0)");

    std::vector<std::vector<double>> paired(g.sizes.size(), std::vector<double>(static_cast<std::size_t>(g.seeds)));
    auto raw = paired, post = paired;
    for (std::int64_t i = 0; i < g.seeds; ++i) {
        const ImpactRow& c = out[static_cast<std::size_t>(i * per_seed)].row;
        r.rows.push_back(c);
        for (std::int64_t s = 0; s < ns; ++s) {
            const ImpactRow& m = out[static_cast<std::size_t>(i * per_seed + 1 + s)].row;
            if (m.mid_start != c.mid_start || m.volume != c.volume)
                throw std::logic_error("impact: burn-in of a metaorder run differs from its control (determinism broken)");
            r.rows.push_back(m);
            const auto si = static_cast<std::size_t>(s), ii = static_cast<std::size_t>(i);
            raw[si][ii] = (m.mid_end - m.mid_start) / r.sigma_ticks;
            paired[si][ii] = ((m.mid_end - m.mid_start) - (c.mid_end - c.mid_start)) / r.sigma_ticks;
            post[si][ii] = ((m.mid_post - m.mid_start) - (c.mid_post - c.mid_start)) / r.sigma_ticks;
            if (m.q_lots > 0) r.min_fill_ratio = std::min(r.min_fill_ratio, static_cast<double>(m.filled) / static_cast<double>(m.q_lots));
        }
    }
    r.curve = make_curve(g, paired), r.curve_unpaired = make_curve(g, raw);
    const Fit f = fit_loglog(g.sizes, means_of(r.curve));
    r.exponent = f.slope, r.ols_se = f.se, r.r2 = f.r2, r.buckets_used = f.used;
    const Boots b = bootstrap(g, paired, 0, threads);
    r.ci_lo = b.loglog.lo, r.ci_hi = b.loglog.hi, r.exponent_se = b.loglog.se, r.boot_failed = b.loglog.failed;
    r.exponent_nls = nls_exponent(g.sizes, means_of(r.curve)), r.nls_ci_lo = b.nls.lo, r.nls_ci_hi = b.nls.hi, r.nls_se = b.nls.se;
    r.exponent_unpaired = fit_loglog(g.sizes, means_of(r.curve_unpaired)).slope;
    const Boots bu = bootstrap(g, raw, 1'000'000, threads);
    r.ci_lo_unpaired = bu.loglog.lo, r.ci_hi_unpaired = bu.loglog.hi;
    r.exponent_nls_unpaired = nls_exponent(g.sizes, means_of(r.curve_unpaired));
    const auto last = g.sizes.size() - 1;
    qc::RunningStats peak, after;
    for (std::size_t i = 0; i < paired[last].size(); ++i) peak.add(paired[last][i]), after.add(post[last][i]);
    r.decay_ratio_after = peak.mean() != 0.0 ? after.mean() / peak.mean() : std::nan("");
    r.outcome = classify_impact(r.exponent, r.ci_lo, r.ci_hi);
    return r;
}

void write_impact_csv(const std::string& path, const ImpactExperiment& r) {
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) throw std::runtime_error("cannot write " + path);
    std::fputs(r.header.c_str(), f);
    std::fprintf(f, "# sigma_ticks=%.9g volume_mean_lots=%.9g min_fill_ratio=%.6g\n", r.sigma_ticks, r.volume_mean, r.min_fill_ratio);
    std::fprintf(f, "# fit: delta=%.6f ols_se=%.6f boot_se=%.6f ci95=[%.6f,%.6f] r2=%.6f buckets=%d boot_failed=%d/%d\n",
                 r.exponent, r.ols_se, r.exponent_se, r.ci_lo, r.ci_hi, r.r2, r.buckets_used, r.boot_failed, r.boot_reps);
    std::fprintf(f, "# secondary (least squares on all bucket means, no positivity needed): delta_nls=%.6f boot_se=%.6f ci95=[%.6f,%.6f] unpaired=%.6f\n",
                 r.exponent_nls, r.nls_se, r.nls_ci_lo, r.nls_ci_hi, r.exponent_nls_unpaired);
    std::fprintf(f, "# unpaired: delta=%.6f ci95=[%.6f,%.6f]\n# decay_ratio_after=%.6f\n# outcome: %s\n",
                 r.exponent_unpaired, r.ci_lo_unpaired, r.ci_hi_unpaired, r.decay_ratio_after, r.outcome.c_str());
    std::fputs("curve,q_over_v,impact_over_sigma,se,n\n", f);
    for (const ImpactPoint& p : r.curve) std::fprintf(f, "paired,%.6g,%.9g,%.9g,%lld\n", p.q_over_v, p.impact_over_sigma, p.se, static_cast<long long>(p.n));
    for (const ImpactPoint& p : r.curve_unpaired) std::fprintf(f, "unpaired,%.6g,%.9g,%.9g,%lld\n", p.q_over_v, p.impact_over_sigma, p.se, static_cast<long long>(p.n));
    std::fputs("seed,size_index,q_over_v,volume,q_lots,filled,mid_start,mid_end,mid_post\n", f);
    for (const ImpactRow& w : r.rows)
        std::fprintf(f, "%lld,%d,%.6g,%.0f,%lld,%lld,%.1f,%.1f,%.1f\n", static_cast<long long>(w.seed), w.size_index, w.q_over_v,
                     w.volume, static_cast<long long>(w.q_lots), static_cast<long long>(w.filled), w.mid_start, w.mid_end, w.mid_post);
    std::fclose(f);
}

}  // namespace meridian::exec
