// Characteristic functions of ln(S_T/S_0): Variance Gamma, CGMY, Merton jump diffusion.
#include <cmath>
#include <stdexcept>

#include "meridian/pricing/cf.hpp"

namespace meridian::pricing {
namespace {
using cd = std::complex<double>;
constexpr cd kI{0.0, 1.0};

class VgCf final : public LogCf {
  public:
    VgCf(double r, double q, double sigma, double theta, double nu, double T)
        : sig_(sigma), th_(theta), nu_(nu), T_(T) {
        const double arg = 1.0 - theta * nu - 0.5 * sigma * sigma * nu;
        if (!(arg > 0.0)) throw std::invalid_argument("vg_cf: need 1 - theta nu - sigma^2 nu / 2 > 0 (E[S_T] finite)");
        drift_ = (r - q + std::log(arg) / nu) * T;
    }
    cd phi(cd u) const override {
        return std::exp(kI * u * drift_) * std::pow(1.0 - kI * u * th_ * nu_ + 0.5 * sig_ * sig_ * nu_ * u * u, -T_ / nu_);
    }
    double c1() const override { return drift_ + th_ * T_; }
    double c2() const override { return (sig_ * sig_ + nu_ * th_ * th_) * T_; }
    double c4() const override {
        const double s2 = sig_ * sig_;
        return 3.0 * (s2 * s2 * nu_ + 2.0 * std::pow(th_, 4) * nu_ * nu_ * nu_ + 4.0 * s2 * th_ * th_ * nu_ * nu_) * T_;
    }
    double T() const override { return T_; }

  private:
    double sig_, th_, nu_, T_, drift_ = 0;
};

class CgmyCf final : public LogCf {
  public:
    CgmyCf(double r, double q, double C, double G, double M, double Y, double T) : C_(C), G_(G), M_(M), Y_(Y), T_(T) {
        gam_ = std::tgamma(-Y);
        // Martingale correction: omega T = -psi(-i) with psi the Levy exponent below.
        omega_ = -T * C * gam_ * (std::pow(M - 1.0, Y) - std::pow(M, Y) + std::pow(G + 1.0, Y) - std::pow(G, Y));
        drift_ = (r - q) * T + omega_;
    }
    cd phi(cd u) const override {
        const cd e = T_ * C_ * gam_ * (std::pow(M_ - kI * u, Y_) - std::pow(M_, Y_) + std::pow(G_ + kI * u, Y_) - std::pow(G_, Y_));
        return std::exp(kI * u * drift_ + e);
    }
    double c1() const override { return drift_ + T_ * C_ * std::tgamma(1.0 - Y_) * (std::pow(M_, Y_ - 1.0) - std::pow(G_, Y_ - 1.0)); }
    double c2() const override { return T_ * C_ * std::tgamma(2.0 - Y_) * (std::pow(M_, Y_ - 2.0) + std::pow(G_, Y_ - 2.0)); }
    double c4() const override { return T_ * C_ * std::tgamma(4.0 - Y_) * (std::pow(M_, Y_ - 4.0) + std::pow(G_, Y_ - 4.0)); }
    double T() const override { return T_; }

  private:
    double C_, G_, M_, Y_, T_, gam_ = 0, omega_ = 0, drift_ = 0;
};

class MertonCf final : public LogCf {
  public:
    MertonCf(double r, double q, double sigma, double lam, double mu_j, double sigma_j, double T)
        : sig_(sigma), lam_(lam), mj_(mu_j), sj_(sigma_j), T_(T) {
        const double kbar = std::exp(mu_j + 0.5 * sigma_j * sigma_j) - 1.0;
        drift_ = (r - q - lam * kbar - 0.5 * sigma * sigma) * T;
    }
    cd phi(cd u) const override {
        return std::exp(kI * u * drift_ - 0.5 * sig_ * sig_ * T_ * u * u +
                        lam_ * T_ * (std::exp(kI * u * mj_ - 0.5 * sj_ * sj_ * u * u) - 1.0));
    }
    double c1() const override { return drift_ + lam_ * T_ * mj_; }
    double c2() const override { return (sig_ * sig_ + lam_ * (mj_ * mj_ + sj_ * sj_)) * T_; }
    double c4() const override {
        const double m2 = mj_ * mj_, s2 = sj_ * sj_;
        return lam_ * T_ * (m2 * m2 + 6.0 * m2 * s2 + 3.0 * s2 * s2);
    }
    double T() const override { return T_; }

  private:
    double sig_, lam_, mj_, sj_, T_, drift_ = 0;
};
}  // namespace

std::unique_ptr<LogCf> vg_cf(double r, double q, double sigma, double theta, double nu, double T) {
    if (!(sigma > 0.0) || !(nu > 0.0) || !(T > 0.0)) throw std::invalid_argument("vg_cf: sigma, nu, T must be positive");
    return std::make_unique<VgCf>(r, q, sigma, theta, nu, T);
}

std::unique_ptr<LogCf> cgmy_cf(double r, double q, double C, double G, double M, double Y, double T) {
    if (!(C > 0.0) || !(G > 0.0) || !(M > 1.0) || !(Y < 2.0) || !(T > 0.0) || Y == 0.0) {
        throw std::invalid_argument("cgmy_cf: need C, G > 0, M > 1, Y < 2, Y != 0, T > 0");
    }
    if (std::fabs(Y - 1.0) < 1e-9) Y = 1.0 + 1e-9;  // Gamma(-Y) has a pole at 1 (the exponent has a finite limit)
    return std::make_unique<CgmyCf>(r, q, C, G, M, Y, T);
}

std::unique_ptr<LogCf> merton_cf(double r, double q, double sigma, double lambda, double mu_j, double sigma_j, double T) {
    if (!(sigma >= 0.0) || !(lambda >= 0.0) || !(sigma_j >= 0.0) || !(T > 0.0)) {
        throw std::invalid_argument("merton_cf: need sigma, lambda, sigma_j >= 0 and T > 0");
    }
    return std::make_unique<MertonCf>(r, q, sigma, lambda, mu_j, sigma_j, T);
}

}  // namespace meridian::pricing
