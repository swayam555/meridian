// Characteristic functions of ln(S_T/S_0): Black-Scholes and Heston (little-trap form).
#include <cmath>
#include <stdexcept>

#include "meridian/pricing/cf.hpp"

namespace meridian::pricing {
namespace {
using cd = std::complex<double>;
constexpr cd kI{0.0, 1.0};

class BsCf final : public LogCf {
  public:
    BsCf(double r, double q, double sigma, double T) : mu_((r - q - 0.5 * sigma * sigma) * T), v_(sigma * sigma * T), T_(T) {}
    cd phi(cd u) const override { return std::exp(kI * u * mu_ - 0.5 * v_ * u * u); }
    double c1() const override { return mu_; }
    double c2() const override { return v_; }
    double T() const override { return T_; }

  private:
    double mu_, v_, T_;
};

class HestonCf final : public LogCf {
  public:
    HestonCf(double r, double q, const HestonParams& p, double T) : p_(p), rq_(r - q), T_(T) {
        const double k = p.kappa, th = p.theta, s = p.sigma, rho = p.rho, v0 = p.v0;
        const double e1 = std::exp(-k * T), e2 = std::exp(-2.0 * k * T);
        c1_ = rq_ * T + (1.0 - e1) * (th - v0) / (2.0 * k) - th * T / 2.0;
        // Fang-Oosterlee Table 11 with the corrected theta (4 e^{-kT} - 5) term (research/02 section 1.2).
        c2_ = (1.0 / (8.0 * k * k * k)) *
              (s * T * k * e1 * (v0 - th) * (8.0 * k * rho - 4.0 * s) + k * rho * s * (1.0 - e1) * (16.0 * th - 8.0 * v0) +
               2.0 * th * k * T * (-4.0 * k * rho * s + s * s + 4.0 * k * k) +
               s * s * ((th - 2.0 * v0) * e2 + th * (4.0 * e1 - 5.0) + 2.0 * v0) +
               8.0 * k * k * (v0 - th) * (1.0 - e1));
        vbar_ = th * T + (v0 - th) * (1.0 - e1) / k;  // integrated mean variance (sigma -> 0 limit)
        if (s >= 1e-6) c4_ = numerical_c4();
    }
    cd phi(cd u) const override {
        if (p_.sigma < 1e-6) return std::exp(kI * u * (rq_ * T_ - 0.5 * vbar_) - 0.5 * vbar_ * u * u);
        return std::exp(log_phi(u));
    }
    double c1() const override { return c1_; }
    double c2() const override { return c2_; }
    double c4() const override { return c4_; }
    double T() const override { return T_; }

  private:
    // ln phi(u) without the outer log (no branch problem near u = 0); sigma >= 1e-6 only.
    cd log_phi(cd u) const {
        const double k = p_.kappa, th = p_.theta, s = p_.sigma, rho = p_.rho;
        const double s2 = s * s;
        const cd iu = kI * u;
        const cd b = k - rho * s * iu;
        const cd d = std::sqrt(b * b + s2 * (iu + u * u));
        const cd g = (b - d) / (b + d);
        const cd edT = std::exp(-d * T_);
        const cd C = rq_ * iu * T_ + (k * th / s2) * ((b - d) * T_ - 2.0 * std::log((1.0 - g * edT) / (1.0 - g)));
        const cd D = ((b - d) / s2) * (1.0 - edT) / (1.0 - g * edT);
        return C + D * p_.v0;
    }
    // Heston has no short closed form for c4 (FO: "involved"). c4 = d^4 ln phi / d(iu)^4 at 0 = 4! [u^4] ln phi, taken
    // from a trapezoid Cauchy integral on the circle |u| = 0.1/sqrt(c2) (64 points: aliasing error (0.1/R)^64, R the
    // radius of analyticity, i.e. rounding level). The earlier real-axis stencil was 4e-5 relative off (0.0074864884
    // against the independent mpmath value 0.0074867822, see LIMITS.md).
    double numerical_c4() const {
        constexpr int kM = 64;
        const double r = 0.1 / std::sqrt(c2_);
        cd acc{0.0, 0.0};
        for (int j = 0; j < kM; ++j) {
            const cd e = std::polar(1.0, 2.0 * std::acos(-1.0) * j / kM);
            acc += log_phi(r * e) * std::pow(std::conj(e), 4);
        }
        return 24.0 * acc.real() / (kM * r * r * r * r);
    }
    HestonParams p_;
    double rq_, T_, c1_ = 0, c2_ = 0, c4_ = 0, vbar_ = 0;
};
}  // namespace

std::unique_ptr<LogCf> bs_cf(double r, double q, double sigma, double T) {
    if (!(sigma > 0.0) || !(T > 0.0)) throw std::invalid_argument("bs_cf: sigma and T must be positive");
    return std::make_unique<BsCf>(r, q, sigma, T);
}

std::unique_ptr<LogCf> heston_cf(double r, double q, const HestonParams& p, double T) {
    if (!(p.kappa > 0.0) || !(p.theta > 0.0) || !(p.sigma >= 0.0) || !(p.v0 > 0.0) || !(T > 0.0) ||
        !(std::fabs(p.rho) < 1.0)) {
        throw std::invalid_argument("heston_cf: need kappa, theta, v0, T > 0, sigma >= 0, |rho| < 1");
    }
    return std::make_unique<HestonCf>(r, q, p, T);
}

}  // namespace meridian::pricing
