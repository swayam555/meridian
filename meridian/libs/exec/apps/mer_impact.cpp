// mer_impact [--seeds=200] [--sizes=0.0025,...] [--threads=N] [--burn=3600] [--duration=120] [--slices=60]
//            [--boot=2000] [--seed0=1] [--out=mer_impact.csv] [--config=default]
// Runs the pre-registered metaorder impact experiment (WP-17) and prints the fitted exponent with its CI, whatever it is.
#include <cstdio>
#include <exception>

#include <qc/cli.hpp>
#include <qc/parallel.hpp>

#include "meridian/core/config.hpp"
#include "meridian/exec/impact_experiment.hpp"

using namespace meridian;

namespace {
int run(int argc, char** argv) {
    const qc::Args args(argc, argv, {"seeds", "sizes", "threads", "burn", "duration", "slices", "boot", "seed0", "out", "config", "quiet"});
    if (args.get_str("config", "default") != "default") {
        std::fprintf(stderr, "usage: mer_impact [--config=default] [--seeds=N] [--sizes=a,b,..] [--threads=N] [--burn=s] "
                             "[--duration=s] [--slices=N] [--boot=N] [--seed0=N] [--out=FILE]\n");
        return 2;
    }
    core::Config cfg;
    if (args.has("seeds")) cfg.set("seeds", args.get_str("seeds", ""));
    if (args.has("sizes")) cfg.set("sizes", args.get_str("sizes", ""));
    if (args.has("burn")) cfg.set("burn_s", args.get_str("burn", ""));
    if (args.has("duration")) cfg.set("duration_s", args.get_str("duration", ""));
    if (args.has("slices")) cfg.set("slices", args.get_str("slices", ""));
    if (args.has("boot")) cfg.set("boot_reps", args.get_str("boot", ""));
    if (args.has("seed0")) cfg.set("seed0", args.get_str("seed0", ""));
    const auto threads = static_cast<unsigned>(args.get_int("threads", qc::default_threads()));
    std::fputs(exec::impact_pre_registration(), stdout);
    std::fflush(stdout);
    const exec::ImpactExperiment r = exec::run_impact_experiment(cfg, threads);
    std::fputs(r.header.c_str(), stdout);
    std::printf("V (lots per burn-in hour) %.1f   sigma %.4f ticks   min fill ratio %.4f\n", r.volume_mean, r.sigma_ticks, r.min_fill_ratio);
    std::printf("%10s %14s %10s %14s %10s\n", "Q/V", "I/sigma paired", "se", "I/sigma raw", "se");
    for (std::size_t i = 0; i < r.curve.size(); ++i)
        std::printf("%10.4f %14.5f %10.5f %14.5f %10.5f\n", r.curve[i].q_over_v, r.curve[i].impact_over_sigma, r.curve[i].se,
                    r.curve_unpaired[i].impact_over_sigma, r.curve_unpaired[i].se);
    std::printf("delta = %.4f  (bootstrap se %.4f, OLS se %.4f)  95%% CI [%.4f, %.4f]  R2 %.4f  buckets %d  boot failed %d/%d\n",
                r.exponent, r.exponent_se, r.ols_se, r.ci_lo, r.ci_hi, r.r2, r.buckets_used, r.boot_failed, r.boot_reps);
    std::printf("secondary (least squares on all bucket means) delta_nls = %.4f  (bootstrap se %.4f)  95%% CI [%.4f, %.4f]\n",
                r.exponent_nls, r.nls_se, r.nls_ci_lo, r.nls_ci_hi);
    std::printf("unpaired delta = %.4f  CI [%.4f, %.4f]\n", r.exponent_unpaired, r.ci_lo_unpaired, r.ci_hi_unpaired);
    std::printf("decay ratio after 2x duration (largest size) = %.4f\n", r.decay_ratio_after);
    std::printf("OUTCOME: %s\n", r.outcome.c_str());
    const std::string out = args.get_str("out", "mer_impact.csv");
    exec::write_impact_csv(out, r);
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_impact: %s\n", e.what());
        return 1;
    }
}
