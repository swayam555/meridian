// Quadratic programming: a dense OSQP-style ADMM solver and a Goldfarb-Idnani dual active-set solver.
#pragma once
#include <span>

#include "meridian/numerics/linalg.hpp"

namespace meridian::numerics {

// OSQP form: minimise 1/2 x'Px + q'x subject to l <= Ax <= u. |bound| >= 1e20 (or +-inf) means "no bound".
// P must be symmetric PSD (the average (P + P')/2 is used); A has m rows and n columns (m may be 0).
struct QpProblem {
    Mat P;
    Vec q;
    Mat A;
    Vec l, u;
};
struct QpSettings {
    double rho = 0.1, sigma = 1e-6, alpha = 1.6, eps_abs = 1e-9, eps_rel = 1e-9;
    int max_iter = 20000;
    bool adaptive_rho = true;
    int adaptive_rho_interval = 25;
    double eq_rho_scale = 1e3;
    bool scaling = true;
    int scaling_iters = 10;
    bool polish = true;
};
enum class QpStatus { Solved, SolvedInaccurate, PrimalInfeasible, DualInfeasible, MaxIter, NonConvex, BadInput };

// ADMM: y are the OSQP multipliers (stationarity P x + q + A'y = 0; y_i < 0 on an active lower bound, > 0 on an
// active upper bound). Active set: y are the Goldfarb-Idnani multipliers in the order [CE rows, CI rows]
// (stationarity G x + g = CE'y_e + CI'y_i, y_i >= 0), see qp_active_set.
struct QpResult {
    Vec x, y;
    QpStatus status = QpStatus::BadInput;
    int iters = 0;
    double obj = 0, prim_res = 0, dual_res = 0;
    bool polished = false;
};
[[nodiscard]] QpResult qp_admm(const QpProblem& p, const QpSettings& s = {});

// Goldfarb-Idnani (1983) dual active set: min 1/2 x'Gx + g'x  s.t.  CE x = ce,  CI x >= ci.  G must be SPD,
// else BadInput. CE or CI may be empty (a default Mat). prim_res is the largest constraint violation and
// dual_res the stationarity residual; PrimalInfeasible if the constraints cannot be satisfied.
[[nodiscard]] QpResult qp_active_set(const Mat& G, const Vec& g, const Mat& CE, const Vec& ce, const Mat& CI,
                                     const Vec& ci);

// max(primal violation, ||P x + q + A'y||_inf, complementarity) for an ADMM-convention (x, y). Complementarity
// is max_i of y_i^+ |u_i - (Ax)_i| + y_i^- |(Ax)_i - l_i|; a multiplier pointing at an absent (infinite) bound
// contributes its own magnitude. Returns +inf for inconsistent sizes or an invalid problem.
[[nodiscard]] double kkt_residual(const QpProblem& p, const QpResult& r);

// Euclidean projection onto {w >= 0, sum w = z} (Duchi et al. 2008, sort based). z > 0 required.
[[nodiscard]] Vec project_simplex(std::span<const double> v, double z = 1.0);
[[nodiscard]] Vec project_box(std::span<const double> v, std::span<const double> lo, std::span<const double> hi);

}  // namespace meridian::numerics
