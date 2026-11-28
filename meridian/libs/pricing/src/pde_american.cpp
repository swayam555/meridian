// Tridiagonal (Thomas) solve for one theta-scheme step, with the American penalty iteration.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "pde_detail.hpp"

namespace meridian::pricing::detail {
namespace {
constexpr double kPenalty = 1e8;  // constraint violation is O(1 / kPenalty) relative
constexpr double kTol = 1e-10, kRound = 1e-12;

// Thomas algorithm with an optional per-node penalty on the diagonal. The matrix is strictly diagonally dominant for
// the grids used here, so no pivoting is needed.
void thomas(const Stencil& L, double th, const std::vector<double>& rhs, const std::vector<double>* payoff,
            const std::vector<char>& active, std::vector<double>& u, std::vector<double>& work) {
    const std::size_t n = u.size() - 1;
    const double a = -th * L.lo, b = 1.0 - th * L.mid, c = -th * L.up;
    work.resize(u.size());
    double prev_c = 0.0, prev_d = u[0];  // row 0 is u_0 = boundary
    for (std::size_t i = 1; i < n; ++i) {
        const bool on = payoff != nullptr && active[i] != 0;
        const double diag = b + (on ? kPenalty : 0.0);
        double d = rhs[i] + (on ? kPenalty * (*payoff)[i] : 0.0);
        if (i == n - 1) d -= c * u[n];
        const double den = diag - a * prev_c;
        prev_c = c / den;
        prev_d = (d - a * prev_d) / den;
        work[i] = prev_c;
        u[i] = prev_d;  // forward-swept right-hand side
    }
    for (std::size_t i = n - 2; i >= 1; --i) u[i] -= work[i] * u[i + 1];
}
}  // namespace

void implicit_solve(const Stencil& L, double theta_dt, const std::vector<double>& rhs, const std::vector<double>* payoff,
                    std::vector<double>& u, std::vector<double>& work) {
    const std::size_t n = u.size() - 1;
    std::vector<char> active(u.size(), 0), next(u.size(), 0);
    if (payoff == nullptr) {
        thomas(L, theta_dt, rhs, nullptr, active, u, work);
        return;
    }
    // Where the payoff is zero the constraint holds automatically (M-matrix, non-negative data), so those nodes are
    // never penalised: otherwise rounding-level values keep toggling them.
    // kRound: a penalised node sits only O((g - u_free) / kPenalty) below g, which can be below one ulp of g; without
    // the margin it flips between active and inactive forever.
    const auto violated = [&](std::size_t i, double v) {
        const double g = (*payoff)[i];
        return g > 0.0 && v < g + kRound * std::max(1.0, g);
    };
    for (std::size_t i = 1; i < n; ++i) active[i] = (*payoff)[i] > 0.0 && u[i] <= (*payoff)[i] ? 1 : 0;
    std::vector<double> last = u;
    // The active set can shrink one node per iteration (monotone semismooth Newton), so allow one per node.
    const std::size_t max_iter = n + 100;
    for (std::size_t it = 0; it < max_iter; ++it) {
        thomas(L, theta_dt, rhs, payoff, active, u, work);
        double change = 0.0;
        for (std::size_t i = 1; i < n; ++i) {
            next[i] = violated(i, u[i]) ? 1 : 0;
            change = std::max(change, std::fabs(u[i] - last[i]) / std::max(1.0, std::fabs(u[i])));
        }
        // Forsyth-Vetzal stopping rule: same active set, or the iterate no longer moves.
        if (next == active || (it > 0 && change < kTol)) return;
        active.swap(next);
        last = u;
    }
    throw std::runtime_error("pde_price_1d: penalty iteration did not converge");
}

}  // namespace meridian::pricing::detail
