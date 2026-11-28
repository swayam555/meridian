// Bertram optimal bands: properties [H], an independent quadrature of the hitting-time integral, soft Monte Carlo.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

#include "meridian/alpha/ou.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/numerics/quadrature.hpp"
#include "meridian/testing/soft.hpp"

using namespace meridian;
namespace mt = meridian::testing;

namespace {
alpha::OuFit make_fit(double theta, double mu, double sigma) {
    alpha::OuFit f;
    f.theta = theta, f.mu = mu, f.sigma = sigma, f.half_life = std::log(2.0) / theta, f.ok = true;
    return f;
}
// Expected time to go from a to m (a < m) and from m to a: the speed-measure double integrals of the OU diffusion,
// with the Gaussian inner integral in closed form through erf (independent of erfi).
double up_time(const alpha::OuFit& f, double a, double m) {
    const double k = std::sqrt(f.theta) / f.sigma, pre = f.sigma * std::sqrt(std::numbers::pi) / (2.0 * std::sqrt(f.theta));
    return 2.0 / (f.sigma * f.sigma) *
           numerics::integrate_adaptive([&](double y) { return std::exp(std::pow(k * (y - f.mu), 2)) * pre * (1.0 + std::erf(k * (y - f.mu))); }, a, m, 1e-13);
}
double down_time(const alpha::OuFit& f, double a, double m) {
    const double k = std::sqrt(f.theta) / f.sigma, pre = f.sigma * std::sqrt(std::numbers::pi) / (2.0 * std::sqrt(f.theta));
    return 2.0 / (f.sigma * f.sigma) *
           numerics::integrate_adaptive([&](double y) { return std::exp(std::pow(k * (y - f.mu), 2)) * pre * (1.0 - std::erf(k * (y - f.mu))); }, a, m, 1e-13);
}
}  // namespace

TEST_CASE("Bertram: bands are symmetric about mu, entry above exit, and the return rate is a strict maximum") {
    const auto fit = make_fit(5.0, 0.2, 0.3);
    for (double cost : {0.005, 0.02, 0.1}) {
        const auto b = alpha::bertram_optimal(fit, cost);
        CHECK(qc::test::close(0.5 * (b.entry + b.exit), fit.mu, 1e-12));  // symmetric around mu
        CHECK(b.entry > b.exit);
        CHECK(b.entry - b.exit > cost);  // a trade must clear its cost: 2 d > c
        CHECK(b.expected_return_per_time > 0.0);
        CHECK(qc::test::close(b.expected_return_per_time, alpha::bertram_return_rate(fit, b.exit, b.entry, cost), 1e-12, 1e-12));
        // perturbing the half-width by +-1% lowers the return (WORKPLAN); the optimum is flat, so the drop is second order
        const double d = b.entry - fit.mu;
        for (double f : {0.99, 1.01}) {
            const double r = alpha::bertram_return_rate(fit, fit.mu - f * d, fit.mu + f * d, cost);
            CHECK(r < b.expected_return_per_time);
        }
        // and nothing on a fine grid beats it (the optimiser found the global maximum)
        double best = 0.0;
        for (int i = 1; i <= 4000; ++i) {
            const double dd = 0.5 * cost + (0.5 * cost + 8.0 * fit.sigma / std::sqrt(fit.theta)) * i / 4000.0;
            best = std::max(best, alpha::bertram_return_rate(fit, fit.mu - dd, fit.mu + dd, cost));
        }
        CHECK(best <= b.expected_return_per_time * (1.0 + 1e-9));
    }
}

TEST_CASE("Bertram: comparative statics") {
    const auto fit = make_fit(5.0, 0.0, 0.3);
    double prev_d = 0.0, prev_r = 1e300;
    for (double cost : {0.01, 0.02, 0.05, 0.1, 0.2}) {
        const auto b = alpha::bertram_optimal(fit, cost);
        CHECK(b.entry > prev_d);  // higher cost, wider bands
        CHECK(b.expected_return_per_time < prev_r);
        prev_d = b.entry, prev_r = b.expected_return_per_time;
    }
    // faster mean reversion at the same stationary sd: higher return per time
    const auto slow = alpha::bertram_optimal(make_fit(5.0, 0.0, 0.3), 0.02);
    const auto fast = alpha::bertram_optimal(make_fit(20.0, 0.0, 0.3 * 2.0), 0.02);  // same stationary sd sigma/sqrt(2 theta)
    CHECK(fast.expected_return_per_time > slow.expected_return_per_time);
    // scale: sigma, cost in X units; multiplying X by 3 multiplies the bands (about mu = 0) and the return by 3
    const auto s1 = alpha::bertram_optimal(make_fit(5.0, 0.0, 0.3), 0.02), s3 = alpha::bertram_optimal(make_fit(5.0, 0.0, 0.9), 0.06);
    CHECK(qc::test::close(s3.entry, 3.0 * s1.entry, 1e-8, 1e-8));
    CHECK(qc::test::close(s3.expected_return_per_time, 3.0 * s1.expected_return_per_time, 1e-8, 1e-8));
    // errors
    CHECK_THROWS_AS((void)alpha::bertram_optimal(fit, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::bertram_optimal(fit, -1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::bertram_optimal(alpha::OuFit{}, 0.1), std::invalid_argument);  // not ok
    CHECK_THROWS_AS((void)alpha::bertram_optimal(fit, 100.0), std::invalid_argument);          // erfi overflow guard
    CHECK_THROWS_AS((void)alpha::bertram_cycle_time(fit, 1.0, 1.0), std::invalid_argument);
}

TEST_CASE("Bertram: the erfi cycle time equals the independent hitting-time quadrature (up time + down time)") {
    // exact identity derived from the speed measure; tolerance rel 1e-8 (quadrature to 1e-13 absolute on integrands of size ~1)
    for (const auto& [theta, mu, sigma] : {std::tuple{5.0, 0.2, 0.3}, std::tuple{1.0, -1.0, 0.5}, std::tuple{30.0, 0.0, 2.0}}) {
        const auto fit = make_fit(theta, mu, sigma);
        const double sd = sigma / std::sqrt(2.0 * theta);
        for (const auto& [lo, hi] : {std::pair{mu - 1.0 * sd, mu + 1.0 * sd}, std::pair{mu - 0.5 * sd, mu + 2.0 * sd},
                                     std::pair{mu - 2.5 * sd, mu - 0.3 * sd}}) {
            const double want = up_time(fit, lo, hi) + down_time(fit, lo, hi);
            const double got = alpha::bertram_cycle_time(fit, lo, hi);
            CHECK(qc::test::close(got, want, 0.0, 1e-8, "cycle"));
        }
    }
}

TEST_CASE("Bertram: Monte Carlo renewal time (soft)") {
    const auto fit = make_fit(5.0, 0.0, 0.3);
    const auto b = alpha::bertram_optimal(fit, 0.05);
    auto rng = core::make_stream(8, 0, core::RngPurpose::TestData);
    const double dt = 5e-5;
    const auto x = alpha::ou_simulate(fit.theta, fit.mu, fit.sigma, dt, 4'000'000, rng);  // 200 years
    // a cycle: hit entry from below, then hit exit from above
    int state = 0;  // 0: waiting for entry, 1: waiting for exit
    std::int64_t last = -1, cycles = 0;
    double total = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (state == 0 && x[i] >= b.entry) {
            state = 1;
        } else if (state == 1 && x[i] <= b.exit) {
            state = 0;
            if (last >= 0) total += static_cast<double>(static_cast<std::int64_t>(i) - last) * dt, ++cycles;
            last = static_cast<std::int64_t>(i);
        }
    }
    REQUIRE(cycles > 30);
    // one cycle = exit -> entry -> exit; sample se ~ 1 / sqrt(cycles)
    std::printf("Bertram MC: %lld cycles, mean %.4f vs formula %.4f\n", static_cast<long long>(cycles), total / static_cast<double>(cycles), b.expected_cycle_time);
    mt::soft_near("soft_bertram_cycle_time_mc", total / static_cast<double>(cycles), b.expected_cycle_time, 0.0, 4.0 / std::sqrt(static_cast<double>(cycles)));
    CHECK(std::fabs(total / static_cast<double>(cycles) / b.expected_cycle_time - 1.0) < 0.5);  // hard backstop, a gross-error catch only
}
