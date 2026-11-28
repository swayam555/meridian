// The metaorder impact experiment (RISKS R2). Hard checks: determinism over threads {1, 4, 16}, the fit is finite with
// its CI computed, mean impact > 0 at the largest size (t > 5, release only). EVERYTHING else is printed or soft: the
// exponent is not asserted (pre-registered, reported whatever it is). The test runs a reduced design (fewer seeds, a
// 30-minute burn-in); the full pre-registered run (200 seeds, 1 hour) is `mer_impact`.
#include <qc/test.hpp>

#include <cmath>
#include <cstring>

#include <qc/parallel.hpp>

#include "meridian/core/config.hpp"
#include "meridian/exec/impact_experiment.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::exec;

namespace {
bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

core::Config small_config() {
    core::Config c;
#ifdef MERIDIAN_TSAN
    c.set("seeds", "3"), c.set("burn_s", "300"), c.set("duration_s", "30"), c.set("slices", "10"), c.set("boot_reps", "50");
    c.set("sizes", "0.02,0.08");
#else
    c.set("seeds", "6"), c.set("burn_s", "600"), c.set("duration_s", "60"), c.set("slices", "20"), c.set("boot_reps", "200");
    c.set("sizes", "0.01,0.04,0.08");
#endif
    return c;
}
}  // namespace

TEST_CASE("impact experiment: bit-identical for threads 1, 4, 16") {
    const core::Config cfg = small_config();
    const ImpactExperiment a = run_impact_experiment(cfg, 1), b = run_impact_experiment(cfg, 4), c = run_impact_experiment(cfg, 16);
    REQUIRE(a.rows.size() == b.rows.size());
    REQUIRE(a.rows.size() == c.rows.size());
    for (const ImpactExperiment* o : {&b, &c}) {
        for (std::size_t i = 0; i < a.rows.size(); ++i) {
            CHECK(a.rows[i].volume == o->rows[i].volume);
            CHECK(same_bits(a.rows[i].mid_start, o->rows[i].mid_start));
            CHECK(same_bits(a.rows[i].mid_end, o->rows[i].mid_end));
            CHECK(same_bits(a.rows[i].mid_post, o->rows[i].mid_post));
            CHECK(a.rows[i].filled == o->rows[i].filled);
        }
        for (std::size_t i = 0; i < a.curve.size(); ++i) {
            CHECK(same_bits(a.curve[i].impact_over_sigma, o->curve[i].impact_over_sigma));
            CHECK(same_bits(a.curve[i].se, o->curve[i].se));
        }
        CHECK(same_bits(a.sigma_ticks, o->sigma_ticks));
        CHECK((same_bits(a.exponent, o->exponent) || (std::isnan(a.exponent) && std::isnan(o->exponent))));
        CHECK((same_bits(a.ci_lo, o->ci_lo) || (std::isnan(a.ci_lo) && std::isnan(o->ci_lo))));
        CHECK((same_bits(a.ci_hi, o->ci_hi) || (std::isnan(a.ci_hi) && std::isnan(o->ci_hi))));
        CHECK((same_bits(a.exponent_se, o->exponent_se) || (std::isnan(a.exponent_se) && std::isnan(o->exponent_se))));
        CHECK((same_bits(a.exponent_nls, o->exponent_nls) || (std::isnan(a.exponent_nls) && std::isnan(o->exponent_nls))));
        CHECK(same_bits(a.nls_ci_lo, o->nls_ci_lo));
        CHECK(a.outcome == o->outcome);
    }
    // the control of each seed has no metaorder: nothing filled; every metaorder fills (the book is deep enough)
    for (const ImpactRow& r : a.rows) {
        if (r.size_index < 0) CHECK(r.filled == 0);
        else CHECK(r.filled == r.q_lots);
    }
}

#ifndef MERIDIAN_TSAN
TEST_CASE("impact experiment: reduced design, mean impact at the largest size is positive; fit finite; outcome printed") {
    core::Config cfg;
    cfg.set("seeds", "60"), cfg.set("burn_s", "1800"), cfg.set("boot_reps", "500");
    const ImpactExperiment r = run_impact_experiment(cfg, 4);
    const ImpactPoint& top = r.curve.back();
    MESSAGE("reduced design (60 seeds, 30 min burn-in): V " << r.volume_mean << " sigma " << r.sigma_ticks << " ticks");
    for (std::size_t i = 0; i < r.curve.size(); ++i)
        MESSAGE("Q/V " << r.curve[i].q_over_v << " paired I/sigma " << r.curve[i].impact_over_sigma << " +- " << r.curve[i].se);
    MESSAGE("delta " << r.exponent << " (boot se " << r.exponent_se << ", OLS se " << r.ols_se << ") CI [" << r.ci_lo << ", " << r.ci_hi
                     << "] buckets " << r.buckets_used << "; decay ratio " << r.decay_ratio_after << "; outcome: " << r.outcome);
    CHECK(top.impact_over_sigma / top.se > 5.0);
    CHECK(std::isfinite(r.exponent));
    CHECK(std::isfinite(r.ci_lo));
    CHECK(std::isfinite(r.ci_hi));
    CHECK(r.ci_lo <= r.exponent + 1e-12);
    CHECK(r.ci_hi >= r.exponent - 1e-12);
    meridian::testing::soft_in("soft_impact_exponent_in_sqrt_band", r.exponent, 0.4, 0.7);
    meridian::testing::soft_true("soft_impact_ci_excludes_1", r.ci_hi < 1.0 || r.ci_lo > 1.0, r.outcome);
    meridian::testing::soft_in("soft_impact_decay_ratio", r.decay_ratio_after, 0.0, 1.0);
}
#endif
