#include "meridian/exec/obizhaeva_wang.hpp"

#include <cmath>
#include <stdexcept>

namespace meridian::exec {

OwSolution ow_optimal(double X, double T, double rho) {
    if (!(T > 0.0) || !(rho > 0.0)) throw std::invalid_argument("ow_optimal: T and rho must be > 0");
    const double x0 = X / (rho * T + 2.0);
    return {x0, x0, rho * x0};
}

double ow_cost(double T, double rho, double x0, double rate, double xT) {
    if (!(T > 0.0) || !(rho > 0.0)) throw std::invalid_argument("ow_cost: T and rho must be > 0");
    const double one_minus_e = -std::expm1(-rho * T), e = std::exp(-rho * T);
    const double cont = rate * (x0 * one_minus_e / rho + (rate / rho) * (T - one_minus_e / rho));
    const double d_end = x0 * e + (rate / rho) * one_minus_e;
    return 0.5 * x0 * x0 + cont + xT * d_end + 0.5 * xT * xT;
}

double ow_optimal_cost(double X, double T, double rho) {
    if (!(T > 0.0) || !(rho > 0.0)) throw std::invalid_argument("ow_optimal_cost: T and rho must be > 0");
    return X * X / (rho * T + 2.0);
}

}  // namespace meridian::exec
