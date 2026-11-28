// Gauss-Legendre rules and adaptive quadrature (Gauss-Kronrod G7K15).
#pragma once
#include <functional>

#include "meridian/numerics/linalg.hpp"

namespace meridian::numerics {

// n-point Gauss-Legendre rule on [-1, 1] (Newton on P_n in extended precision). Nodes ascending and exactly
// symmetric (x[n-1-i] == -x[i]). Throws std::invalid_argument for n < 1.
struct GaussRule {
    Vec x, w;
};
[[nodiscard]] GaussRule gauss_legendre(int n);
// Integral of f over [a, b] with the n-point rule (a > b gives the negated integral).
[[nodiscard]] double integrate_gl(const std::function<double(double)>& f, double a, double b, int n);
// Adaptive G7K15 on [a, b] by bisection. An interval is accepted when |K15 - G7| <= its share of tol (the share
// halves with every bisection) or at max_depth. The Kronrod value is returned.
[[nodiscard]] double integrate_adaptive(const std::function<double(double)>& f, double a, double b,
                                        double tol = 1e-12, int max_depth = 50);
// Integral over [a, infinity) by x = a + t/(1-t), t in [0, 1), then integrate_adaptive.
[[nodiscard]] double integrate_semi_infinite(const std::function<double(double)>& f, double a, double tol = 1e-12);

}  // namespace meridian::numerics
