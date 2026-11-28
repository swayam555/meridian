// Internal: the fractional Adams weights and solver.
#pragma once
#include <complex>
#include <vector>

namespace meridian::pricing::detail {

// Uniform grid t_j = j dt, j = 0..N. All weights depend only on (alpha, N, dt).
struct AdamsGrid {
    AdamsGrid(double alpha, double T, int N);
    double alpha, dt;
    int N;
    double cb, ca;                // dt^alpha / Gamma(alpha + 1), dt^alpha / Gamma(alpha + 2)
    std::vector<double> b, w, a0;  // predictor b_m, interior corrector w_m (m = n - j), first-node corrector a0_n
};

// Solves h = I^alpha (c + beta h + gamma h^2) with h(0) = 0. h and f receive N + 1 values of h and F(h).
void adams_solve(const AdamsGrid& g, std::complex<double> c, std::complex<double> beta, double gamma,
                 std::vector<std::complex<double>>& h, std::vector<std::complex<double>>& f);

}  // namespace meridian::pricing::detail
