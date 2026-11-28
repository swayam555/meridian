// OU exact MLE: the AR(1) mapping, simulation recovery with standard errors, and failure modes.
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "meridian/alpha/ou.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian;

TEST_CASE("OU: noiseless AR(1) path gives theta, mu and half-life through the exact mapping b = exp(-theta dt)") {
    const double theta = 5.0, mu = 0.2, dt = 1.0 / 252.0;
    std::vector<double> x(60);
    const double b = std::exp(-theta * dt);
    for (std::size_t t = 0; t < x.size(); ++t) x[t] = mu + (1.3 - mu) * std::pow(b, static_cast<double>(t));
    const auto f = alpha::ou_fit(x, dt);
    REQUIRE(f.ok);
    CHECK(qc::test::close(f.theta, theta, 1e-9, 0.0, "theta"));  // abs 1e-9: -ln(b_hat)/dt amplifies the 1e-15 error of b_hat by 252
    CHECK(qc::test::close(f.mu, mu, 1e-9, 0.0, "mu"));
    CHECK(qc::test::close(f.half_life * f.theta, std::log(2.0), 1e-14));  // formula, abs 1e-14
    CHECK(f.sigma < 1e-6);                                                // no innovations, no volatility
    CHECK(f.se_theta < 1e-6);
}

TEST_CASE("OU: simulated path (theta = 5, mu = 0, sigma = 0.3, dt = 1/252, n = 1e5) is recovered within standard errors") {
    const double theta = 5.0, mu = 0.0, sigma = 0.3, dt = 1.0 / 252.0;
    const std::int64_t n = 100000;
    auto rng = core::make_stream(42, 0, core::RngPurpose::TestData);
    const auto x = alpha::ou_simulate(theta, mu, sigma, dt, n, rng);
    const auto f = alpha::ou_fit(x, dt);
    REQUIRE(f.ok);
    std::printf("OU fit: theta %.4f (se %.4f) mu %.5f sigma %.5f half-life %.5f\n", f.theta, f.se_theta, f.mu, f.sigma, f.half_life);
    CHECK(std::fabs(f.theta - theta) <= 4.0 * f.se_theta);  // 4 se (TESTPLAN 2.3; WORKPLAN says 3, the looser wins)
    CHECK(f.se_theta > 0.05);                               // theory: sqrt(2 theta / T) = 0.16 for T = 397 years
    CHECK(f.se_theta < 0.5);
    const double T = static_cast<double>(n) * dt;
    const double se_mu = sigma / (theta * std::sqrt(T));  // Var(mean of an OU path) = sigma^2 / (theta^2 T)
    CHECK(std::fabs(f.mu - mu) <= 4.0 * se_mu);
    CHECK(std::fabs(f.sigma - sigma) <= 4.0 * sigma / std::sqrt(2.0 * static_cast<double>(n)));  // Var(log sigma_hat) = 1 / (2 n)
    CHECK(qc::test::close(f.half_life, std::log(2.0) / f.theta, 1e-14, 1e-14));
}

TEST_CASE("OU: se_theta is a calibrated standard error (100 seeds, z-scores)") {
    const double theta = 5.0, sigma = 0.3, dt = 1.0 / 252.0;
    const std::int64_t n = 20000;
    const int K = 100;
    double sz = 0.0, sz2 = 0.0;
    for (int s = 0; s < K; ++s) {
        auto rng = core::make_stream(900 + static_cast<std::uint64_t>(s), 0, core::RngPurpose::TestData);
        const auto f = alpha::ou_fit(alpha::ou_simulate(theta, 0.0, sigma, dt, n, rng), dt);
        REQUIRE(f.ok);
        const double z = (f.theta - theta) / f.se_theta;
        sz += z, sz2 += z * z;
    }
    // theta_hat has an upward small-sample bias of about (1 + 3b) / (n b dt) (Marriott-Pope, a textbook [K] formula used
    // here only as an allowance), about 0.05 per unit of se 0.35: the mean z may sit that far above 0.
    const double b = std::exp(-theta * dt);
    const double bias_z = (1.0 + 3.0 * b) / (static_cast<double>(n) * b * dt) / std::sqrt(2.0 * theta / (static_cast<double>(n) * dt));
    std::printf("OU z-scores: mean %.3f (bias allowance %.3f), mean z^2 %.3f\n", sz / K, bias_z, sz2 / K);
    CHECK(std::fabs(sz / K) <= 4.0 / std::sqrt(static_cast<double>(K)) + 2.0 * bias_z);
    CHECK(std::fabs(sz2 / K - 1.0) <= 4.0 * std::sqrt(2.0 / K) + 2.0 * bias_z);  // Var(z^2) = 2 for a standard normal
}

TEST_CASE("OU: non-mean-reverting inputs and argument errors") {
    std::vector<double> up(50), alt(50);
    for (std::size_t t = 0; t < up.size(); ++t) up[t] = std::pow(1.01, static_cast<double>(t)), alt[t] = std::pow(-0.5, static_cast<double>(t));
    const auto a = alpha::ou_fit(up, 0.1), b = alpha::ou_fit(alt, 0.1);
    CHECK_FALSE(a.ok);  // slope > 1
    CHECK_FALSE(b.ok);  // slope < 0
    CHECK(std::isnan(a.theta));
    CHECK_THROWS_AS((void)alpha::ou_fit(up, 0.0), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::ou_fit(std::vector<double>(5, 1.0), 0.1), std::invalid_argument);
    CHECK_THROWS_AS((void)alpha::ou_fit(std::vector<double>(50, 1.0), 0.1), std::invalid_argument);  // constant
    auto rng = core::make_stream(1, 0, core::RngPurpose::TestData);
    CHECK_THROWS_AS((void)alpha::ou_simulate(-1.0, 0.0, 1.0, 0.1, 10, rng), std::invalid_argument);
}

TEST_CASE("OU: the simulator has the stationary law sigma^2 / (2 theta) and lag-1 autocorrelation exp(-theta dt)") {
    const double theta = 20.0, sigma = 0.5, dt = 0.01;
    auto rng = core::make_stream(3, 0, core::RngPurpose::TestData);
    const std::int64_t n = 400000;
    const auto x = alpha::ou_simulate(theta, 1.0, sigma, dt, n, rng);
    double m = 0, v = 0, c = 0;
    for (double e : x) m += e;
    m /= static_cast<double>(n);
    for (std::size_t i = 0; i < x.size(); ++i) {
        v += (x[i] - m) * (x[i] - m);
        if (i) c += (x[i] - m) * (x[i - 1] - m);
    }
    const double var = sigma * sigma / (2.0 * theta);
    // effective sample size of an AR(1) with b = exp(-0.2): n (1 - b) / (1 + b); se(var_hat) ~ var sqrt(2 / n_eff) (Gaussian)
    const double b = std::exp(-theta * dt), n_eff = static_cast<double>(n) * (1 - b * b) / (1 + b * b);
    CHECK(std::fabs(v / static_cast<double>(n) - var) <= 4.0 * var * std::sqrt(2.0 / n_eff));
    CHECK(std::fabs(c / v - b) <= 4.0 * std::sqrt((1 - b * b) / static_cast<double>(n)));
}
