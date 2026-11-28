// The pre-registered metaorder impact experiment (RISKS R2, WORKPLAN WP-17): does a latent-liquidity crowd give
// square-root impact in Meridian's simulator? The design, estimator, bootstrap and the outcome sentences are fixed in
// impact_experiment.cpp (kPreRegistration) BEFORE any run. Whatever comes out is reported. Nothing is tuned.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "meridian/core/config.hpp"

namespace meridian::exec {

struct ImpactPoint {
    double q_over_v;
    double impact_over_sigma;  // mean over seeds of the paired impact, in units of sigma
    double se;                 // its standard error over seeds
    std::int64_t n;            // seeds
};

// One (seed, size) simulation. size_index -1 is the no-metaorder control of that seed.
struct ImpactRow {
    std::int64_t seed;
    int size_index;
    double q_over_v;           // nominal
    double volume;             // lots traded in the burn-in hour
    std::int64_t q_lots, filled;
    double mid_start, mid_end, mid_post;  // ticks (half-ticks possible)
};

struct ImpactExperiment {
    std::vector<ImpactPoint> curve;           // primary estimator: paired with the same seed's control
    std::vector<ImpactPoint> curve_unpaired;  // sensitivity: raw side * (mid_end - mid_start) / sigma
    double exponent = 0.0, exponent_se = 0.0;  // OLS slope of log I on log Q/V over bucket means; se = bootstrap sd
    double ols_se = 0.0, r2 = 0.0;             // OLS standard error of the slope (6 points) and R^2
    double ci_lo = 0.0, ci_hi = 0.0;           // 95% bootstrap percentile CI of the exponent
    double exponent_unpaired = 0.0, ci_lo_unpaired = 0.0, ci_hi_unpaired = 0.0;
    // Secondary estimator (does not classify the outcome): least-squares power law on all bucket means.
    double exponent_nls = 0.0, nls_se = 0.0, nls_ci_lo = 0.0, nls_ci_hi = 0.0, exponent_nls_unpaired = 0.0;
    double decay_ratio_after = 0.0;            // paired impact at end + 2 duration over the paired impact at end (largest size)
    double sigma_ticks = 0.0;                  // sd of the mid change over one metaorder duration, burn-in windows pooled
    double volume_mean = 0.0;                  // lots per burn-in hour
    double min_fill_ratio = 1.0;
    int boot_reps = 0, boot_failed = 0;        // replicates without >= 3 positive buckets
    int buckets_used = 0;                      // buckets with a positive mean in the point estimate
    std::string outcome;                       // one of the pre-declared sentences
    std::string header;                        // the configuration, as comment lines
    std::vector<ImpactRow> rows;
};

// Keys (all optional; the defaults ARE the pre-registered design): sizes (comma separated Q/V list), seeds, seed0,
// burn_s, duration_s, slices, boot_reps, boot_seed, and the crowd: density_slope, reveal_ticks, refresh_rate, fund_vol,
// unit, max_ticks, noise_rate. The result is bit-identical for any `threads`.
[[nodiscard]] ImpactExperiment run_impact_experiment(const core::Config&, unsigned threads);

// The pre-declared outcome sentence for a fitted exponent and its 95% CI.
[[nodiscard]] std::string classify_impact(double exponent, double ci_lo, double ci_hi);
// The text of the pre-registration (design, bands, sentences).
[[nodiscard]] const char* impact_pre_registration();
// Per-seed rows, curve and fit, preceded by the header, as CSV. Throws std::runtime_error if the file cannot be written.
void write_impact_csv(const std::string& path, const ImpactExperiment&);

}  // namespace meridian::exec
