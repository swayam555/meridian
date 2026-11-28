// Merton jump diffusion: COS on merton_cf against the closed-form series (two independent methods).
#include <cmath>
#include <qc/test.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/merton.hpp"

using namespace meridian::pricing;

TEST_CASE("Merton: COS of merton_cf equals merton_series(200 terms), abs 1e-10 [H]") {
    struct P {
        double sigma, lambda, mu_j, sigma_j, T;
    };
    for (const P& p : {P{0.2, 0.5, -0.1, 0.15, 1.0}, P{0.15, 1.0, -0.2, 0.25, 0.5}, P{0.3, 0.2, 0.05, 0.1, 2.0}}) {
        const auto cf = merton_cf(0.05, 0.01, p.sigma, p.lambda, p.mu_j, p.sigma_j, p.T);
        for (double K : {75.0, 95.0, 100.0, 120.0}) {
            for (bool call : {true, false}) {
                const double a = cos_price(*cf, 100, K, 0.05, 0.01, call, {512, 12.0, true});
                const double b = merton_series(100, K, p.T, 0.05, 0.01, p.sigma, p.lambda, p.mu_j, p.sigma_j, call, 200);
                INFO("lambda " << p.lambda << " K " << K << " call " << call << " cos " << a << " series " << b);
                CHECK(std::fabs(a - b) <= 1e-10);
            }
        }
    }
}

TEST_CASE("Merton series limits and invariants") {
    // lambda = 0: plain Black-Scholes (only the n = 0 term, weight exp(0) = 1): abs 1e-13
    CHECK(std::fabs(merton_series(100, 100, 1.0, 0.05, 0.0, 0.2, 0.0, -0.1, 0.1, true) - bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, true)) <= 1e-13);
    // zero-size jumps (mu_j = 0, sigma_j = 0) are also plain BS: abs 1e-12 (Poisson weights sum to 1)
    CHECK(std::fabs(merton_series(100, 110, 1.0, 0.05, 0.0, 0.2, 2.0, 0.0, 0.0, true) - bs_price(100, 110, 1.0, 0.05, 0.0, 0.2, true)) <= 1e-12);
    // put-call parity of the series: abs 1e-11 (the compensated jump process is a martingale)
    const double c = merton_series(100, 95, 1.0, 0.05, 0.01, 0.2, 0.5, -0.1, 0.15, true);
    const double p = merton_series(100, 95, 1.0, 0.05, 0.01, 0.2, 0.5, -0.1, 0.15, false);
    CHECK(std::fabs((c - p) - (100.0 * std::exp(-0.01) - 95.0 * std::exp(-0.05))) <= 1e-11);
    CHECK_THROWS_AS((void)(merton_series(100, 95, 0.0, 0.05, 0.01, 0.2, 0.5, -0.1, 0.15, true)), std::invalid_argument);
}
