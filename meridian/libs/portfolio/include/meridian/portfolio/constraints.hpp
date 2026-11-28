// Constraint builder for the numerics QP, and the common solver wrapper used by every optimiser here.
#pragma once
#include <limits>

#include "meridian/numerics/qp.hpp"

namespace meridian::portfolio {

// Constraints on the weight vector w (n assets). Empty vectors / matrices mean "not present".
struct Constraints {
    bool long_only = false;                 // w >= 0 (combined with lo by taking the larger bound)
    bool budget = true;                     // sum w = budget_value
    double budget_value = 1.0;
    numerics::Vec lo, hi;                   // per-asset bounds, size 0 or n
    numerics::Mat A_eq;                     // A_eq w = b_eq
    numerics::Vec b_eq;
    numerics::Mat A_ineq;                   // A_ineq w <= b_ineq
    numerics::Vec b_ineq;
    double max_turnover = -1;               // sum |w - w_prev| <= max_turnover; negative = no limit
    numerics::Vec w_prev;                   // size n when max_turnover >= 0
};

// exp_ret is NaN when the optimiser was given no expected returns (min_variance). w is empty, and exp_ret/vol are
// NaN, unless status is Solved or SolvedInaccurate. kkt is numerics::kkt_residual of the QP actually solved, after
// its objective has been divided by the mean diagonal of the quadratic term (so it does not depend on the units of
// the covariance). Status Solved implies kkt < 1e-8.
struct Solution {
    numerics::Vec w;
    double exp_ret = std::numeric_limits<double>::quiet_NaN();
    double vol = std::numeric_limits<double>::quiet_NaN();
    numerics::QpStatus status = numerics::QpStatus::BadInput;
    double kkt = std::numeric_limits<double>::infinity();
};

// min 1/2 x'Px + q'x subject to the constraints. The first n entries of x are the weights. When max_turnover >= 0
// there are n further auxiliary variables t >= |w - w_prev| with sum t <= max_turnover.
// Throws std::invalid_argument on inconsistent sizes.
[[nodiscard]] numerics::QpProblem build_qp(const numerics::Mat& P, const numerics::Vec& q, const Constraints& c);

namespace detail {

inline constexpr double kKktTol = 1e-8;

struct QpSolve {
    numerics::Vec x;
    numerics::QpStatus status = numerics::QpStatus::BadInput;
    double kkt = std::numeric_limits<double>::infinity();
    bool used_active_set = false;
};
// Normalises the objective and runs ADMM with polish. If that does not reach kkt < 1e-8 (and ADMM did not report
// infeasibility), Goldfarb-Idnani is used, with proximal-point iterations when P is only semidefinite. A problem
// without constraint rows is solved directly.
[[nodiscard]] QpSolve solve_qp(numerics::QpProblem p);

// min 1/2 w'Pw + q'w under the constraints. The turnover limit is added only if the solution without it breaks it
// (otherwise the auxiliary variables would not be unique). exp_ret and vol are left unset.
[[nodiscard]] Solution solve_weights(const numerics::Mat& P, const numerics::Vec& q, const Constraints& c);

// Throws std::invalid_argument unless cov is a non-empty square finite matrix.
void check_cov(const numerics::Mat& cov, const char* who);

}  // namespace detail
}  // namespace meridian::portfolio
