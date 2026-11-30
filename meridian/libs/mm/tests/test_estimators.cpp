// Online volatility (EWMA) and the fill-intensity fit. Stat tests use literal seeds and tolerances in standard errors
// (TESTPLAN 2.3); a failure is a bug, never a reason to change a seed.
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/mm/estimators.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
using namespace meridian::mm;
using meridian::testing::soft_near;
using qc::test::close;

TEST_CASE("EwmaVol: prior, exact one-step formula, argument checks [H]") {
    EwmaVol v(300.0, 0.4, 60.0);
    CHECK(close(v.sigma(), 0.4, 1e-15));
    v.update(0, 100.0);  // the first call only sets the reference
    CHECK(close(v.sigma(), 0.4, 1e-15));
    // one step of dt = 2 s with dm = 0.5: num = s0^2 P d + dm^2, den = P d + dt, d = 2^(-dt/halflife)
    v.update(2'000'000'000, 100.5);
    const double d = std::exp(-std::log(2.0) * 2.0 / 300.0);
    CHECK(close(v.variance(), (0.16 * 60.0 * d + 0.25) / (60.0 * d + 2.0), 1e-14, 1e-14));
    // time going backwards is ignored
    const double before = v.variance();
    v.update(1'000'000'000, 150.0);
    CHECK(v.variance() == before);
    CHECK_THROWS_AS(EwmaVol(0.0, 1.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(EwmaVol(1.0, 0.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(EwmaVol(1.0, 1.0, -1.0), std::invalid_argument);
}

TEST_CASE("EwmaVol recovers sigma of a random walk, whatever the sampling rate [H in expectation]") {
    const double sigma = 0.3, halflife = 200.0;
    for (const double dt : {0.01, 0.5}) {
        auto rng = core::make_stream(77, static_cast<std::uint64_t>(dt * 100), core::RngPurpose::TestData);
        EwmaVol v(halflife, 1.0, 10.0);  // prior far from the truth: it must wash out
        double mid = 100.0;
        const std::int64_t steps = static_cast<std::int64_t>(4000.0 / dt);  // 20 halflives
        for (std::int64_t i = 1; i <= steps; ++i) {
            mid += sigma * std::sqrt(dt) * rng.normal();
            v.update(static_cast<Ts>(static_cast<double>(i) * dt * 1e9), mid);
        }
        // Effective sample n = 2 tau / dt with tau = halflife / ln 2; sd(var_hat)/var = sqrt(2/n). Tolerance 5 sd of sigma.
        const double tau = halflife / std::log(2.0), n = 2.0 * tau / dt, rel_sd_sigma = 0.5 * std::sqrt(2.0 / n);
        MESSAGE("dt " << dt << " sigma_hat " << v.sigma() << " rel sd " << rel_sd_sigma);
        CHECK(std::fabs(v.sigma() / sigma - 1.0) < 5.0 * rel_sd_sigma);
    }
}

namespace {
struct Sim {
    std::vector<double> depth, fills, exposure;
};
// One Bernoulli trial of length dt per draw, success probability A exp(-k depth) dt; `n` trials at each depth.
Sim simulate(std::uint64_t seed, double A, double k, int n_depths, double spacing, std::int64_t n, double dt) {
    auto rng = core::make_stream(seed, 0, core::RngPurpose::TestData);
    Sim s;
    for (int i = 0; i < n_depths; ++i) {
        const double d = spacing * i, p = A * std::exp(-k * d) * dt;
        double f = 0;
        for (std::int64_t j = 0; j < n; ++j) f += rng.uniform() < p;
        s.depth.push_back(d), s.fills.push_back(f), s.exposure.push_back(static_cast<double>(n) * dt);
    }
    return s;
}
}  // namespace

TEST_CASE("intensity fit recovers k from 1e6 Bernoulli trials over 10 depths [H in expectation]") {
    // lambda(delta) = 1.5 exp(-0.8 delta), 1e5 trials of 0.1 s per depth, depths 0, 0.5, ..., 4.5 (p <= 0.15)
    const Sim s = simulate(2026, 1.5, 0.8, 10, 0.5, 100'000, 0.1);
    const IntensityFit w = fit_intensity_counts(s.depth, s.fills, s.exposure);
    MESSAGE("weighted fit: A " << w.A << " k " << w.k << " se_k " << w.se_k << " z " << (w.k - 0.8) / w.se_k);
    CHECK(w.n == 10);
    CHECK(std::fabs(w.k - 0.8) <= 3.0 * w.se_k);
    CHECK(w.se_k < 0.02);  // sanity of the scale: about 1/sqrt(sum fills x var(depth))
    std::vector<double> rate;
    for (std::size_t i = 0; i < s.depth.size(); ++i) rate.push_back(s.fills[i] / s.exposure[i]);
    const IntensityFit o = fit_intensity(s.depth, rate);
    MESSAGE("OLS fit: A " << o.A << " k " << o.k << " se_k " << o.se_k << " z " << (o.k - 0.8) / o.se_k);
    CHECK(o.n == 10);
    CHECK(std::fabs(o.k - 0.8) <= 3.0 * o.se_k);
    // A is a [S] number here: no se is reported for it
    soft_near("soft_intensity_A_weighted", w.A, 1.5, 0.0, 0.05);
}

TEST_CASE("intensity fit: the weighted se is honest, z ~ N(0,1) over 200 replications [H in expectation]") {
    int within3 = 0, within1 = 0;
    for (std::uint64_t rep = 0; rep < 200; ++rep) {
        const Sim s = simulate(9000 + rep, 1.5, 0.8, 10, 0.5, 20'000, 0.1);
        const IntensityFit w = fit_intensity_counts(s.depth, s.fills, s.exposure);
        const double z = std::fabs(w.k - 0.8) / w.se_k;
        within3 += z < 3.0, within1 += z < 1.0;
    }
    MESSAGE("within 3 se: " << within3 << "/200, within 1 se: " << within1 << "/200 (expected 199.4 and 136.5)");
    CHECK(within3 >= 195);  // a correct se gives 99.7%; 195 is 5.6 binomial sd below the mean
    CHECK(within1 >= 112);  // 68.3% expected, sd 6.6 -> 3.7 sd below
    CHECK(within1 <= 161);  // and 3.7 sd above: the se is not too conservative either
}

TEST_CASE("intensity fit: exact data and argument checks [H]") {
    std::vector<double> d{0, 1, 2, 3, 4}, r, f, e;
    for (double x : d) r.push_back(2.5 * std::exp(-0.6 * x)), f.push_back(1000.0 * std::exp(-0.6 * x)), e.push_back(1000.0 / 2.5);
    const IntensityFit a = fit_intensity(d, r), b = fit_intensity_counts(d, f, e);
    CHECK(close(a.k, 0.6, 1e-12));
    CHECK(close(a.A, 2.5, 1e-12, 1e-12));
    CHECK(close(b.k, 0.6, 1e-12));
    CHECK(close(b.A, 2.5, 1e-12, 1e-12));
    CHECK_THROWS_AS((void)fit_intensity({0, 1}, {1, 2, 3}), std::invalid_argument);
    CHECK_THROWS_AS((void)fit_intensity({0, 1}, {1, 0.5}), std::invalid_argument);     // two points
    CHECK_THROWS_AS((void)fit_intensity({0, 1, 2}, {1, 0, -1}), std::invalid_argument);  // one positive rate
    CHECK_THROWS_AS((void)fit_intensity_counts({0, 1, 2}, {5, 0.5, 3}, {1, 1, 1}), std::invalid_argument);  // fills < 1 dropped -> 2
    // zero-rate points are dropped, the rest still fit exactly
    const IntensityFit c = fit_intensity({0, 1, 2, 3, 9}, {2.5, 2.5 * std::exp(-0.6), 2.5 * std::exp(-1.2), 2.5 * std::exp(-1.8), 0.0});
    CHECK(c.n == 4);
    CHECK(close(c.k, 0.6, 1e-12));
}
