// Brent root and minimum, Nelder-Mead.
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>

#include "meridian/numerics/optim.hpp"

using namespace meridian::numerics;
namespace mt = meridian::testing;

TEST_CASE("brent_root: Dottie number [H, abs 1e-14]") {
    const auto r = brent_root([](double x) { return std::cos(x) - x; }, 0.0, 1.0);
    CHECK(r.converged);
    CHECK(qc::test::close(r.x, 0.7390851332151607, 1e-14));  // Dottie number, reference converged past double
    mt::soft_in("brent_root_iters", r.iters, 1, 50);          // [S] implementation detail
}

TEST_CASE("brent_root: closed-form roots, endpoints, reversed bracket, no bracket") {
    CHECK(qc::test::close(brent_root([](double x) { return x * x - 2.0; }, 0.0, 2.0).x, std::sqrt(2.0), 1e-14));
    CHECK(qc::test::close(brent_root([](double x) { return std::exp(x) - 5.0; }, -10.0, 10.0).x, std::log(5.0), 1e-14));
    CHECK(qc::test::close(brent_root([](double x) { return x * x * x - 8.0; }, 5.0, 0.0).x, 2.0, 1e-14));  // b < a
    const auto at_end = brent_root([](double x) { return x - 1.0; }, 1.0, 3.0);
    CHECK(at_end.converged);
    CHECK(at_end.x == 1.0);
    const auto none = brent_root([](double x) { return x * x + 1.0; }, -1.0, 1.0);
    CHECK_FALSE(none.converged);
    // steep, nearly flat then sharp: bisection fallback must still bracket
    const auto hard = brent_root([](double x) { return std::pow(x, 9) - 1e-9; }, 0.0, 1.0);
    CHECK(hard.converged);
    CHECK(qc::test::close(hard.x, 0.1, 1e-14));
}

TEST_CASE("brent_min: parabola [H, abs 1e-8] and other closed forms") {
    const auto r = brent_min([](double x) { return (x - 2.0) * (x - 2.0) + 1.0; }, 0.0, 5.0);
    CHECK(r.converged);
    CHECK(qc::test::close(r.x, 2.0, 1e-8));  // sqrt(eps) limit of parabolic minimisation
    CHECK(qc::test::close(brent_min([](double x) { return std::cos(x); }, 2.0, 4.0).x, std::acos(-1.0), 1e-6));
    // minimum of x - ln x at 1
    CHECK(qc::test::close(brent_min([](double x) { return x - std::log(x); }, 0.1, 10.0).x, 1.0, 1e-6));
}

TEST_CASE("Nelder-Mead: Rosenbrock to abs 1e-5 [H]") {
    const auto rosen = [](std::span<const double> x) {
        const double a = 1.0 - x[0], b = x[1] - x[0] * x[0];
        return a * a + 100.0 * b * b;
    };
    const auto r = nelder_mead(rosen, {-1.2, 1.0}, 0.5);
    CHECK(r.converged);
    CHECK(qc::test::close(r.x[0], 1.0, 1e-5));  // derivative-free: ftol 1e-12 gives x to about 1e-6
    CHECK(qc::test::close(r.x[1], 1.0, 1e-5));
    CHECK(r.f <= 1e-10);
    MESSAGE("Nelder-Mead Rosenbrock: " << r.iters << " iterations, x = (" << r.x[0] << ", " << r.x[1] << ")");
}

TEST_CASE("Nelder-Mead: separable quadratic in 4 dimensions and max_iter reporting") {
    const auto bowl = [](std::span<const double> x) {
        double s = 0;
        for (std::size_t i = 0; i < x.size(); ++i) s += (i + 1.0) * (x[i] - static_cast<double>(i)) * (x[i] - static_cast<double>(i));
        return s;
    };
    const auto r = nelder_mead(bowl, {3.0, -2.0, 1.0, 5.0}, 1.0);
    CHECK(r.converged);
    for (std::size_t i = 0; i < 4; ++i) CHECK(qc::test::close(r.x[i], static_cast<double>(i), 1e-4));
    const auto stopped = nelder_mead(bowl, {3.0, -2.0, 1.0, 5.0}, 1.0, 1e-12, 5);
    CHECK_FALSE(stopped.converged);
    CHECK(stopped.iters == 5);
}
