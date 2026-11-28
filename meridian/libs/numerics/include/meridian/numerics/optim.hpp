// Optimisation: Levenberg-Marquardt (moved from roughvol, namespace changed), Brent root and minimum, Nelder-Mead.
#pragma once
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "meridian/numerics/linalg.hpp"

namespace meridian::numerics {

// Levenberg-Marquardt, Madsen-Nielsen-Tingleff 2004, Algorithm 3.16.
struct LmOptions {
    int max_iter = 50;
    double tau = 1e-3, eps_grad = 1e-10, eps_step = 1e-10;
    bool fd_jacobian = false;   // true: never request J, always build it by forward differences (step 1e-7 (1+|x_j|))
};
// One accepted step (iter 0 is the starting point).
struct LmTraceRow {
    int iter;
    double cost, mu;
    std::vector<double> x;
};
struct LmResult {
    std::vector<double> x;
    double cost;  // 0.5 * ||r||^2 at x
    int iterations, evaluations;
    bool converged;
    std::string reason;  // "gradient", "step" or "max_iter"
    std::vector<LmTraceRow> trace;
};
// r = residual vector at x. J is nullptr when only residuals are wanted (trial points, finite differences);
// otherwise the callback fills it (rows = residuals, cols = parameters). A callback that leaves a non-null J empty
// (0 x 0) makes LM fall back to forward differences for that point.
using ResidualFn = std::function<void(std::span<const double> x, Vec& r, Mat* J)>;
// Minimises 0.5*||r(x)||^2 from x0. A std::exception thrown by the residual function at a trial point rejects that
// step; at the starting point it propagates.
[[nodiscard]] LmResult levenberg_marquardt(const ResidualFn& f, Vec x0, const LmOptions& opt = {});

struct RootResult {
    double x;
    int iters;
    bool converged;
};
// Brent's zeroin on [a, b]; f(a) and f(b) must differ in sign (else converged = false, x = the endpoint with the
// smaller |f|). Terminates when the bracket is within 2 eps |x| + xtol / 2 or f == 0.
[[nodiscard]] RootResult brent_root(const std::function<double(double)>& f, double a, double b, double xtol = 1e-14,
                                    int max_iter = 200);
// Brent's fmin (golden section plus parabolic interpolation) on [a, b]. Limited to about sqrt(eps) in x.
[[nodiscard]] RootResult brent_min(const std::function<double(double)>& f, double a, double b, double xtol = 1e-10,
                                   int max_iter = 200);
struct NmResult {
    Vec x;
    double f;
    int iters;
    bool converged;
};
// Nelder-Mead (1, 2, 0.5, 0.5) from the simplex x0 + step e_i. Stops when f_max - f_min <= ftol and the simplex
// has shrunk below sqrt(ftol) (max-norm), or after max_iter iterations.
[[nodiscard]] NmResult nelder_mead(const std::function<double(std::span<const double>)>& f, Vec x0, double step,
                                   double ftol = 1e-12, int max_iter = 20000);

}  // namespace meridian::numerics
