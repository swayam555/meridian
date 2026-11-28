#include "meridian/exec/almgren_chriss.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace meridian::exec {
namespace {
void check(const AcParams& p) {
    if (p.N < 1) throw std::invalid_argument("AcParams: N = " + std::to_string(p.N) + " must be >= 1");
    if (!(p.T > 0.0)) throw std::invalid_argument("AcParams: T must be > 0");
    if (!(p.X >= 0.0)) throw std::invalid_argument("AcParams: X must be >= 0");
    if (!(p.sigma >= 0.0)) throw std::invalid_argument("AcParams: sigma must be >= 0");
    if (!(p.lambda >= 0.0)) throw std::invalid_argument("AcParams: lambda must be >= 0");
    if (!(p.eta > 0.0)) throw std::invalid_argument("AcParams: eta must be > 0");
    const double et = p.eta - 0.5 * p.gamma * (p.T / p.N);
    if (!(et > 0.0)) throw std::invalid_argument("AcParams: eta_tilde = eta - gamma*tau/2 must be > 0");
}
double eta_tilde(const AcParams& p) { return p.eta - 0.5 * p.gamma * (p.T / p.N); }
std::size_t sz(int k) { return static_cast<std::size_t>(k); }

Schedule from_holdings(std::vector<double> x) {
    Schedule s;
    s.holdings = std::move(x);
    s.trades.resize(s.holdings.size() - 1);
    for (std::size_t k = 1; k < s.holdings.size(); ++k) s.trades[k - 1] = s.holdings[k - 1] - s.holdings[k];
    return s;
}

// kappa such that cosh(kappa tau) = 1 + z, z = kt2 tau^2 / 2, computed as acosh(1 + z) = log1p(z + sqrt(z (2 + z))).
double acosh1p_over_tau(double z, double tau) { return std::log1p(z + std::sqrt(z * (2.0 + z))) / tau; }

Schedule trajectory(const AcParams& p, double kappa) {
    const double tau = p.T / p.N;
    std::vector<double> x(sz(p.N) + 1);
    for (int k = 0; k <= p.N; ++k) x[sz(k)] = p.X * ac_sinh_ratio(kappa, (p.N - k) * tau, p.T);
    x[0] = p.X;
    x[sz(p.N)] = 0.0;
    return from_holdings(std::move(x));
}
}  // namespace

double ac_sinh_ratio_series(double kappa, double t_rem, double T) {
    // sinh(a)/sinh(b) = (a/b) S(a^2) / S(b^2) with S(u) = sum_k u^k / (2k+1)!; a/b = t_rem/T exactly.
    auto S = [](double u) {
        double term = 1.0, sum = 1.0;
        for (int k = 1; k <= 6; ++k) {
            term *= u / ((2.0 * k) * (2.0 * k + 1.0));
            sum += term;
        }
        return sum;
    };
    const double a = kappa * t_rem, b = kappa * T;
    return (t_rem / T) * S(a * a) / S(b * b);
}

double ac_sinh_ratio_direct(double kappa, double t_rem, double T) {
    const double a = kappa * t_rem, b = kappa * T;
    // sinh a / sinh b = e^{a-b} (1 - e^{-2a}) / (1 - e^{-2b})
    return std::exp(a - b) * (-std::expm1(-2.0 * a)) / (-std::expm1(-2.0 * b));
}

double ac_sinh_ratio(double kappa, double t_rem, double T) {
    return kappa * T < kAcSeriesSwitch ? ac_sinh_ratio_series(kappa, t_rem, T) : ac_sinh_ratio_direct(kappa, t_rem, T);
}

Schedule ac_continuous(const AcParams& p) {
    check(p);
    return trajectory(p, std::sqrt(p.lambda * p.sigma * p.sigma / p.eta));
}

double ac_kappa_discrete(const AcParams& p) {
    check(p);
    const double tau = p.T / p.N, kt2 = p.lambda * p.sigma * p.sigma / eta_tilde(p);
    return acosh1p_over_tau(0.5 * kt2 * tau * tau, tau);
}

Schedule ac_discrete(const AcParams& p) { return trajectory(p, ac_kappa_discrete(p)); }

Schedule ac_discrete_tridiagonal(const AcParams& p) {
    check(p);
    const double tau = p.T / p.N, kt2 = p.lambda * p.sigma * p.sigma / eta_tilde(p);
    const double diag = 2.0 + kt2 * tau * tau;
    const int m = p.N - 1;  // unknowns x_1..x_{N-1}:  -x_{j-1} + diag x_j - x_{j+1} = 0
    std::vector<double> x(sz(p.N) + 1, 0.0);
    x[0] = p.X;
    if (m > 0) {
        std::vector<double> c(sz(m)), d(sz(m));
        for (int j = 0; j < m; ++j) {
            const double denom = (j == 0) ? diag : diag + c[sz(j - 1)];
            c[sz(j)] = -1.0 / denom;
            d[sz(j)] = (j == 0) ? p.X / denom : d[sz(j - 1)] / denom;
        }
        x[sz(m)] = d[sz(m - 1)];
        for (int j = m - 2; j >= 0; --j) x[sz(j + 1)] = d[sz(j)] - c[sz(j)] * x[sz(j + 2)];
    }
    return from_holdings(std::move(x));
}

AcCost ac_cost(const AcParams& p, const Schedule& s) {
    check(p);
    if (s.holdings.size() != sz(p.N) + 1 || s.trades.size() != sz(p.N))
        throw std::invalid_argument("ac_cost: schedule must have N+1 holdings and N trades");
    const double tau = p.T / p.N, et = eta_tilde(p);
    double abs_sum = 0.0, sq_sum = 0.0, xsq = 0.0;
    for (int k = 1; k <= p.N; ++k) {
        const double nk = s.trades[sz(k - 1)], xk = s.holdings[sz(k)];
        abs_sum += std::fabs(nk), sq_sum += nk * nk, xsq += xk * xk;
    }
    return {0.5 * p.gamma * p.X * p.X + p.epsilon * abs_sum + (et / tau) * sq_sum, p.sigma * p.sigma * tau * xsq};
}

std::vector<AcCost> ac_frontier(const AcParams& base, std::span<const double> lambdas) {
    std::vector<AcCost> out;
    out.reserve(lambdas.size());
    for (double lam : lambdas) {
        AcParams p = base;
        p.lambda = lam;
        out.push_back(ac_cost(p, ac_discrete(p)));
    }
    return out;
}

double ac_lambda_for_kappaT(const AcParams& base, double kappaT) {
    check(base);
    if (!(kappaT >= 0.0)) throw std::invalid_argument("ac_lambda_for_kappaT: kappaT must be >= 0");
    if (!(base.sigma > 0.0)) throw std::invalid_argument("ac_lambda_for_kappaT: sigma must be > 0");
    const double tau = base.T / base.N, kappa = kappaT / base.T;
    const double s = std::sinh(0.5 * kappa * tau);
    return 4.0 * s * s / (tau * tau) * eta_tilde(base) / (base.sigma * base.sigma);  // discrete kappa~ = kappa
}

std::vector<Qty> round_schedule(std::span<const double> n, Qty X) {
    std::vector<Qty> out(n.size());
    double cum = 0.0;
    Qty prev = 0;
    for (std::size_t k = 0; k < n.size(); ++k) {
        cum += n[k];
        const Qty c = (k + 1 == n.size()) ? X : static_cast<Qty>(std::llround(cum));
        out[k] = c - prev;
        prev = c;
    }
    return out;
}

}  // namespace meridian::exec
