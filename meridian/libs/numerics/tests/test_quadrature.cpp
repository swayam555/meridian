// Gauss-Legendre rules, adaptive G7K15, semi-infinite transform.
#include <qc/test.hpp>

#include <cmath>
#include <numbers>

#include "meridian/numerics/quadrature.hpp"

using namespace meridian::numerics;

TEST_CASE("GL: closed-form small rules [H]") {
    const GaussRule g1 = gauss_legendre(1);
    CHECK(g1.x[0] == 0.0);
    CHECK(g1.w[0] == 2.0);
    const GaussRule g2 = gauss_legendre(2);
    CHECK(qc::test::close(g2.x[0], -1.0 / std::sqrt(3.0), 2e-16));
    CHECK(qc::test::close(g2.x[1], 1.0 / std::sqrt(3.0), 2e-16));
    CHECK(qc::test::close(g2.w[0], 1.0, 1e-15));
    const GaussRule g3 = gauss_legendre(3);
    CHECK(g3.x[1] == 0.0);
    CHECK(qc::test::close(g3.x[2], std::sqrt(0.6), 1e-15));
    CHECK(qc::test::close(g3.w[1], 8.0 / 9.0, 1e-15));
    CHECK(qc::test::close(g3.w[0], 5.0 / 9.0, 1e-15));
    CHECK_THROWS_AS((void)gauss_legendre(0), std::invalid_argument);
}

TEST_CASE("GL: n-point rule is exact for x^k, k <= 2n-1, n = 1..64 [H, rel 1e-14]") {
    double worst = 0;
    for (int n = 1; n <= 64; ++n) {
        const GaussRule r = gauss_legendre(n);
        for (int k = 0; k <= 2 * n - 1; ++k) {
            double s = 0;
            for (std::size_t i = 0; i < r.x.size(); ++i) s += r.w[i] * std::pow(r.x[i], k);
            const double want = k % 2 == 1 ? 0.0 : 2.0 / (k + 1);
            // odd moments cancel to zero, so they use an absolute 1e-14; even moments rel 1e-14
            CHECK_MESSAGE(qc::test::close(s, want, k % 2 == 1 ? 1e-14 : 0.0, k % 2 == 1 ? 0.0 : 1e-14),
                          "n=" << n << " k=" << k << " got " << s << " want " << want);
            worst = std::max(worst, std::fabs(s - want) / std::max(std::fabs(want), 1e-300) * (k % 2 == 1 ? 0 : 1));
        }
    }
    MESSAGE("worst even-moment relative error " << worst);
}

TEST_CASE("GL: weights sum to 2, nodes exactly symmetric and ascending [H, abs 1e-14]") {
    for (int n = 1; n <= 64; ++n) {
        const GaussRule r = gauss_legendre(n);
        double sw = 0;
        for (double w : r.w) sw += w;
        CHECK(qc::test::close(sw, 2.0, 1e-14));
        for (int i = 0; i < n; ++i) {
            const auto a = static_cast<std::size_t>(i), b = static_cast<std::size_t>(n - 1 - i);
            CHECK(r.x[a] == -r.x[b]);
            CHECK(r.w[a] == r.w[b]);
            CHECK(r.w[a] > 0);
            if (i > 0) CHECK(r.x[a] > r.x[a - 1]);
        }
    }
}

TEST_CASE("integrate_gl on a general interval") {
    CHECK(qc::test::close(integrate_gl([](double x) { return std::sin(x); }, 0.0, std::numbers::pi, 20), 2.0, 1e-14));
    CHECK(qc::test::close(integrate_gl([](double x) { return x * x; }, 1.0, 4.0, 2), 21.0, 1e-13));  // exact for degree 2 with n = 2
    CHECK(qc::test::close(integrate_gl([](double x) { return std::exp(x); }, 3.0, 0.0, 16), -(std::exp(3.0) - 1.0), 1e-13));
}

TEST_CASE("adaptive G7K15 [H, abs 1e-12]") {
    CHECK(qc::test::close(integrate_adaptive([](double x) { return std::sin(x); }, 0.0, std::numbers::pi), 2.0, 1e-12));
    CHECK(qc::test::close(integrate_adaptive([](double x) { return std::sqrt(x); }, 0.0, 1.0), 2.0 / 3.0, 1e-12));
    CHECK(qc::test::close(integrate_adaptive([](double x) { return std::exp(-x * x); }, -6.0, 6.0), std::sqrt(std::numbers::pi), 1e-12));
    CHECK(qc::test::close(integrate_adaptive([](double x) { return std::cos(50.0 * x); }, 0.0, 1.0), std::sin(50.0) / 50.0, 1e-12));
    CHECK(qc::test::close(integrate_adaptive([](double x) { return std::fabs(x - 0.3); }, 0.0, 1.0), 0.5 * 0.09 + 0.5 * 0.49, 1e-12));  // kink
    CHECK(integrate_adaptive([](double x) { return x; }, 2.0, 2.0) == 0.0);
    CHECK(qc::test::close(integrate_adaptive([](double x) { return x; }, 1.0, 0.0), -0.5, 1e-15));
}

TEST_CASE("semi-infinite transform [H, abs 1e-11]") {
    CHECK(qc::test::close(integrate_semi_infinite([](double x) { return std::exp(-x * x); }, 0.0), std::sqrt(std::numbers::pi) / 2.0, 1e-11));
    CHECK(qc::test::close(integrate_semi_infinite([](double x) { return std::exp(-x); }, 0.0), 1.0, 1e-11));
    CHECK(qc::test::close(integrate_semi_infinite([](double x) { return std::exp(-x); }, 2.0), std::exp(-2.0), 1e-11));
    CHECK(qc::test::close(integrate_semi_infinite([](double x) { return 1.0 / (1.0 + x * x); }, 0.0), std::numbers::pi / 2.0, 1e-9));  // algebraic tail
}
