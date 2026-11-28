// Internal: the grid and theta-scheme step shared by pde_cn.cpp (time march) and pde_american.cpp (penalty solve).
#pragma once
#include <vector>

namespace meridian::pricing::detail {

// Constant-coefficient operator L u_i = lo u_{i-1} + mid u_i + up u_{i+1} (central differences in log-space).
struct Stencil {
    double lo, mid, up;
};
// Solves (I - theta dt L) u = rhs on the interior nodes 1..n-1; u[0] and u[n] hold the boundary values on entry.
// With `payoff` non-null the American constraint u >= payoff is imposed by penalty iteration, starting from the
// incoming interior values of u. `work` is scratch space.
void implicit_solve(const Stencil& L, double theta_dt, const std::vector<double>& rhs, const std::vector<double>* payoff,
                    std::vector<double>& u, std::vector<double>& work);

}  // namespace meridian::pricing::detail
