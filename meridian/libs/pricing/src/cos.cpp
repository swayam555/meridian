#include "meridian/pricing/cos.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace meridian::pricing {
namespace {
using cd = std::complex<double>;

// Put payoff coefficients on z = ln(S_T/K) in [a, b]: U_k = 2/(b-a) (psi_k(a,d) - chi_k(a,d)), d = min(b, 0).
void put_coefficients(double a, double b, int N, std::vector<double>& U) {
    const double d = std::min(b, 0.0);
    const double bma = b - a, pi = std::numbers::pi;
    const double ea = std::exp(a), ed = std::exp(d);
    for (int k = 0; k < N; ++k) {
        if (a >= 0.0) {
            U[static_cast<std::size_t>(k)] = 0.0;
            continue;
        }
        const double w = k * pi / bma;
        double chi, psi;
        if (k == 0) {
            chi = ed - ea;
            psi = d - a;
        } else {
            const double arg = w * (d - a);
            const double c = std::cos(arg), s = std::sin(arg);
            chi = (c * ed - ea + w * s * ed) / (1.0 + w * w);
            psi = s / w;
        }
        U[static_cast<std::size_t>(k)] = 2.0 / bma * (psi - chi);
    }
}
}  // namespace

std::vector<double> cos_strip(const LogCf& cf, double S, std::span<const double> K, double r, double q, bool call,
                              const CosConfig& cfg) {
    if (cfg.N < 2 || !(cfg.L > 0.0) || !(S > 0.0)) throw std::invalid_argument("cos_strip: need N >= 2, L > 0, S > 0");
    const double T = cf.T();
    double v = cf.c2();
    if (cfg.use_c4) v += std::sqrt(std::fabs(cf.c4()));
    const double w = cfg.L * std::sqrt(std::fabs(v));
    const double c1 = cf.c1();
    const double bma = 2.0 * w;
    // F_k = Re[phi(u_k) exp(i u_k (w - c1))] does not depend on the strike (the strike only shifts the interval).
    std::vector<double> F(static_cast<std::size_t>(cfg.N));
    for (int k = 0; k < cfg.N; ++k) {
        const double u = k * std::numbers::pi / bma;
        F[static_cast<std::size_t>(k)] = (cf.phi(cd(u, 0.0)) * std::exp(cd(0.0, u * (w - c1)))).real();
    }
    F[0] *= 0.5;  // the primed sum halves the k = 0 term
    std::vector<double> out(K.size()), U(static_cast<std::size_t>(cfg.N));
    const double dr = std::exp(-r * T), fwd_q = S * std::exp(-q * T);
    for (std::size_t j = 0; j < K.size(); ++j) {
        if (!(K[j] > 0.0)) throw std::invalid_argument("cos_strip: strike must be positive");
        const double x = std::log(S / K[j]);
        put_coefficients(x + c1 - w, x + c1 + w, cfg.N, U);
        double sum = 0.0;
        for (int k = 0; k < cfg.N; ++k) sum += F[static_cast<std::size_t>(k)] * U[static_cast<std::size_t>(k)];
        const double put = K[j] * dr * sum;
        out[j] = call ? put + fwd_q - K[j] * dr : put;
    }
    return out;
}

double cos_price(const LogCf& cf, double S, double K, double r, double q, bool call, const CosConfig& cfg) {
    return cos_strip(cf, S, std::span<const double>(&K, 1), r, q, call, cfg)[0];
}

}  // namespace meridian::pricing
