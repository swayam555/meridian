// Special functions. Every hard tolerance is an identity, a closed form or a reference converged past the tolerance.
#include <qc/stats.hpp>
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>
#include <complex>
#include <numbers>

#include "meridian/numerics/special.hpp"

using namespace meridian::numerics;
using Cx = std::complex<double>;

TEST_CASE("norm_inv [H]") {
    CHECK(qc::test::close(norm_inv(0.975), 1.959963984540054, 1e-15));  // AS241 accuracy ~1e-16
    CHECK(norm_inv(0.5) == 0.0);
    CHECK(qc::test::close(norm_inv(0.9), 1.2815515655446004, 1e-15));
    CHECK(qc::test::close(norm_inv(0.995), 2.5758293035489004, 1e-14));
    CHECK(qc::test::close(norm_inv(0.025), -1.959963984540054, 1e-15));  // antisymmetry
    CHECK(norm_inv(0.0) == -std::numeric_limits<double>::infinity());
    CHECK(norm_inv(1.0) == std::numeric_limits<double>::infinity());
    CHECK(std::isnan(norm_inv(1.5)));
    // round trip with qc::norm_cdf over 1e4 points in [1e-12, 1 - 1e-12], rel 1e-13
    double worst = 0;
    for (int i = 0; i < 10000; ++i) {
        const double t = (i + 0.5) / 10000.0;
        const double p = 1e-12 + (1.0 - 2e-12) * t;
        const double got = qc::norm_cdf(norm_inv(p));
        worst = std::max(worst, std::fabs(got - p) / p);
        CHECK(qc::test::close(got, p, 0.0, 1e-13));
    }
    // the far tails (r > 5 branch)
    for (double p : {1e-15, 1e-20, 1e-100, 1e-300}) CHECK(qc::test::close(qc::norm_cdf(norm_inv(p)), p, 0.0, 1e-12));
    MESSAGE("norm_inv round trip worst relative error " << worst);
}

TEST_CASE("chi2_inv and chi2_cdf [H]") {
    CHECK(qc::test::close(chi2_inv(0.95, 1), 3.841458820694124, 1e-11));
    CHECK(qc::test::close(chi2_inv(0.95, 2), 5.991464547107979, 1e-11));
    CHECK(qc::test::close(chi2_inv(0.95, 2), -2.0 * std::log(0.05), 1e-12));  // k = 2 closed form
    for (double k : {1.0, 2.0, 5.0, 10.0, 30.0}) {
        for (double p : {1e-6, 0.001, 0.05, 0.3, 0.5, 0.9, 0.95, 0.999, 1.0 - 1e-9}) {
            const double x = chi2_inv(p, k);
            CHECK_MESSAGE(qc::test::close(chi2_cdf(x, k), p, 1e-12), "k=" << k << " p=" << p << " x=" << x);
        }
    }
    CHECK(chi2_inv(0.0, 3) == 0.0);
    CHECK(chi2_inv(1.0, 3) == std::numeric_limits<double>::infinity());
    CHECK(qc::test::close(chi2_cdf(1.0, 2.0), 1.0 - std::exp(-0.5), 1e-14));
    CHECK(qc::test::close(chi2_cdf(3.841458820694124, 1.0), 0.95, 1e-12));  // = erf(sqrt(x/2))
    CHECK(qc::test::close(chi2_cdf(2.0, 1.0), std::erf(1.0), 1e-14));
}

TEST_CASE("erfi [H]") {
    CHECK(qc::test::close(erfi(1.0), 1.6504257588, 1e-9));  // the reference has 10 digits
    CHECK(qc::test::close(erfi(1.0), 1.6504257587975428, 1e-14));
    for (double x : {0.1, 0.7, 2.5, 6.0, 8.0, 12.0}) CHECK(erfi(-x) == -erfi(x));
    CHECK(erfi(0.0) == 0.0);
    // series and Dawson asymptotic agree at and around the switch point (rel 1e-12)
    for (double x : {kErfiSwitch, kErfiSwitch + 0.5, kErfiSwitch + 1.0, 8.0}) {
        CHECK_MESSAGE(qc::test::close(erfi_series(x), erfi_asymptotic(x), 0.0, 1e-12), "x=" << x);
    }
    CHECK(qc::test::close(erfi(kErfiSwitch), erfi_asymptotic(kErfiSwitch), 0.0, 1e-12));  // continuity across the switch
    CHECK(qc::test::close(erfi(std::nextafter(kErfiSwitch, 10.0)), erfi(kErfiSwitch), 0.0, 1e-12));
    // derivative identity d/dx erfi = 2/sqrt(pi) exp(x^2), central difference
    for (double x : {0.5, 3.0}) {
        const double h = 1e-5, d = (erfi(x + h) - erfi(x - h)) / (2 * h);
        CHECK(qc::test::close(d, 2.0 / std::sqrt(std::numbers::pi) * std::exp(x * x), 0.0, 1e-8));
    }
}

TEST_CASE("gamma and beta identities, Student t [H]") {
    CHECK(qc::test::close(lgamma_(0.5), std::log(std::sqrt(std::numbers::pi)), 1e-13));
    CHECK(lgamma_(1.0) == 0.0);
    CHECK(lgamma_(2.0) == 0.0);
    CHECK(qc::test::close(lgamma_(10.0), std::log(362880.0), 1e-13));          // 9!
    CHECK(qc::test::close(lgamma_(100.0), 359.1342053695754, 1e-11));         // ln 99!
    CHECK(qc::test::close(lgamma_(0.1), 2.252712651734206, 1e-13));
    CHECK(qc::test::close(lgamma_(-0.5), std::log(2.0 * std::sqrt(std::numbers::pi)), 1e-13));  // Gamma(-1/2) = -2 sqrt(pi)
    CHECK(std::isinf(lgamma_(0.0)));
    CHECK(qc::test::close(tgamma_(5.0), 24.0, 0, 1e-14));
    CHECK(qc::test::close(tgamma_(-0.5), -2.0 * std::sqrt(std::numbers::pi), 0, 1e-13));
    CHECK(std::isnan(tgamma_(-2.0)));
    CHECK(rgamma_(-3.0) == 0.0);
    for (double x : {0.3, 1.7, 4.2, 9.9}) CHECK(qc::test::close(tgamma_(x + 1.0), x * tgamma_(x), 0, 1e-13));  // recurrence
    for (double x : {0.0, 0.01, 0.5, 1.0, 3.0, 10.0, 40.0}) {
        CHECK(qc::test::close(gamma_p(1.0, x), 1.0 - std::exp(-x), 1e-13));  // P(1, x) = 1 - e^{-x}
        CHECK(qc::test::close(gamma_p(2.5, x) + gamma_q(2.5, x), 1.0, 1e-13));
    }
    CHECK(qc::test::close(gamma_p(0.5, 2.0), std::erf(std::sqrt(2.0)), 1e-13));  // P(1/2, x) = erf(sqrt x)
    for (double x : {0.0, 0.1, 0.5, 0.93, 1.0}) CHECK(qc::test::close(beta_inc(1.0, 1.0, x), x, 1e-13));
    CHECK(qc::test::close(beta_inc(2.0, 3.0, 0.4), 0.5248, 1e-13));  // I_x(2,3) = 6x^2 - 8x^3 + 3x^4 at 0.4
    for (double x : {0.2, 0.6}) CHECK(qc::test::close(beta_inc(2.5, 4.0, x), 1.0 - beta_inc(4.0, 2.5, 1.0 - x), 1e-13));
    CHECK(qc::test::close(beta_inc(0.5, 0.5, 0.5), 0.5, 1e-13));
    CHECK(qc::test::close(student_t_cdf(0.0, 4.0), 0.5, 1e-15));
    CHECK(qc::test::close(student_t_cdf(1.5, 7.0) + student_t_cdf(-1.5, 7.0), 1.0, 1e-14));
    CHECK(qc::test::close(student_t_cdf(1.0, 1.0), 0.75, 1e-13));  // Cauchy: 1/2 + atan(1)/pi
    CHECK(qc::test::close(student_t_inv(0.975, 4.0), 2.7764451051977987, 1e-10));
    CHECK(qc::test::close(student_t_inv(0.975, 1.0), std::tan(0.475 * std::numbers::pi), 1e-9));  // Cauchy quantile
    {
        const double p = 0.975;  // nu = 2 closed form
        CHECK(qc::test::close(student_t_inv(p, 2.0), (2 * p - 1) / std::sqrt(2 * p * (1 - p)), 1e-10));
    }
    CHECK(qc::test::close(student_t_inv(0.025, 4.0), -2.7764451051977987, 1e-10));
    CHECK(student_t_inv(0.5, 9.0) == 0.0);
    for (double nu : {1.0, 3.0, 10.0, 50.0}) {
        for (double p : {0.001, 0.2, 0.7, 0.99}) CHECK(qc::test::close(student_t_cdf(student_t_inv(p, nu), nu), p, 1e-12));
    }
}

TEST_CASE("binomial") {
    CHECK(binomial(10, 3) == 120.0);
    CHECK(binomial(52, 5) == 2598960.0);
    CHECK(binomial(60, 30) == static_cast<double>(118264581564861424LL));  // exact integer arithmetic
    CHECK(binomial(7, 0) == 1.0);
    CHECK(binomial(7, 7) == 1.0);
    CHECK(binomial(5, 6) == 0.0);
    CHECK(binomial(5, -1) == 0.0);
    CHECK(qc::test::close(binomial(200, 100), 9.054851465610324e58, 0, 1e-12));
}

TEST_CASE("Mittag-Leffler [H]") {
    for (Cx z : {Cx(-3.0), Cx(-1.0), Cx(0.5), Cx(2.0, 1.0), Cx(0.0, 3.0), Cx(-4.0, 2.0)}) {  // E_{1,1}(z) = e^z
        const Cx got = mittag_leffler(1.0, 1.0, z), want = std::exp(z);
        CHECK_MESSAGE(std::abs(got - want) <= 1e-12 * std::abs(want), "z=" << z << " got " << got << " want " << want);
    }
    for (double x : {1.0, 2.0}) {  // E_{2,1}(-x^2) = cos x
        const Cx got = mittag_leffler(2.0, 1.0, Cx(-x * x));
        CHECK_MESSAGE(std::abs(got - std::cos(x)) <= 1e-12 * std::fabs(std::cos(x)), "x=" << x << " got " << got);
        CHECK(std::fabs(got.imag()) <= 1e-15);
    }
    for (double z : {-3.0, 0.7}) {  // E_{1,2}(z) = (e^z - 1)/z
        const Cx got = mittag_leffler(1.0, 2.0, Cx(z));
        CHECK(std::abs(got - (std::exp(z) - 1.0) / z) <= 1e-12 * std::fabs((std::exp(z) - 1.0) / z));
    }
    {  // E_{2,2}(z^2)... E_{2,2}(-x^2) = sin(x)/x
        const Cx got = mittag_leffler(2.0, 2.0, Cx(-2.25));
        CHECK(std::abs(got - std::sin(1.5) / 1.5) <= 1e-12);
    }
    for (double beta : {0.5, 1.0, 1.5, 2.0, 3.0}) {  // E_{alpha,beta}(0) = 1/Gamma(beta)
        const double want = beta == 0.5 ? 1.0 / std::sqrt(std::numbers::pi) : beta == 1.5 ? 2.0 / std::sqrt(std::numbers::pi) : beta == 3.0 ? 0.5 : 1.0;
        for (double alpha : {0.3, 1.0, 1.7}) CHECK(qc::test::close(mittag_leffler(alpha, beta, Cx(0.0)).real(), want, 0, 1e-13));
    }
    // asymptotic branch only: E_{1,1}(-20) = e^{-20} to rel 1e-8
    CHECK(std::fabs(mittag_leffler(1.0, 1.0, Cx(-20.0)).real() - std::exp(-20.0)) <= 1e-8 * std::exp(-20.0));
    // extra closed forms for the same branch: E_{1,2}(-7) = (e^-7 - 1)/(-7); E_{1/2,1}(-x) = e^{x^2} erfc(x) (x = 8)
    CHECK(std::fabs(mittag_leffler(1.0, 2.0, Cx(-7.0)).real() - (std::exp(-7.0) - 1.0) / -7.0) <= 1e-8 * (1.0 / 7.0));
    CHECK(std::fabs(mittag_leffler(0.5, 1.0, Cx(-8.0)).real() - std::exp(64.0) * std::erfc(8.0)) <= 1e-8 * std::exp(64.0) * std::erfc(8.0));
    // series and asymptotic meet near the boundary (|z| = 5 vs 5.0001) for E_{1,1}
    CHECK(std::fabs(mittag_leffler(1.0, 1.0, Cx(-5.0)).real() - mittag_leffler(1.0, 1.0, Cx(-5.0001)).real() - (std::exp(-5.0) - std::exp(-5.0001))) <= 1e-12);
    // outside the tested range the function says so instead of guessing
    CHECK(std::isnan(mittag_leffler(1.0, 1.0, Cx(10.0)).real()));
    CHECK(std::isnan(mittag_leffler(-1.0, 1.0, Cx(0.5)).real()));
}
