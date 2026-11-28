// Rough Heston characteristic function of ln(S_T/S_0), usable with cos_price.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "meridian/pricing/rough_heston.hpp"
#include "rough_heston_detail.hpp"

namespace meridian::pricing {
namespace {
using cd = std::complex<double>;
constexpr double kStiffMax = 0.3;  // the explicit scheme was observed to blow up from about 0.43 (alpha = 1)
constexpr int kRefine = 8, kRefineFloor = 1600;

class RoughHestonCf final : public LogCf {
  public:
    RoughHestonCf(double r, double q, const RoughHestonParams& p, double T, int N)
        : p_(p), rq_(r - q), T_(T), grid_(p.alpha, T, N) {
        cumulants();
    }
    cd phi(cd u) const override { return std::exp(log_phi(u)); }
    double c1() const override { return c1_; }
    double c2() const override { return c2_; }
    double c4() const override { return c4_; }
    double T() const override { return T_; }

  private:
    // When the Riccati cannot be resolved stably with the largest step count: returns -infinity (phi = 0) if |phi| is
    // already below 1e-10 at the largest resolvable argument on the same ray, and throws otherwise.
    cd log_phi(cd u) const {
        const cd i(0.0, 1.0);
        const cd c = -0.5 * (u * u + i * u);
        const cd beta = i * u * p_.rho * p_.nu - p_.lambda;
        const double gamma = 0.5 * p_.nu * p_.nu;
        // Stiffness of one step: |dF/dh| at h = 0 and at the stable root of F, times dt^alpha / Gamma(alpha + 2).
        const double jac = std::max(std::abs(beta), std::abs(std::sqrt(beta * beta - 4.0 * gamma * c)));
        const double stiff = grid_.ca * jac;
        const detail::AdamsGrid* g = &grid_;
        std::unique_ptr<detail::AdamsGrid> fine;
        if (stiff > kStiffMax) {
            const double want = std::ceil(grid_.N * std::pow(stiff / kStiffMax, 1.0 / p_.alpha));
            const double cap = std::max(kRefine * grid_.N, kRefineFloor);
            if (want > cap) {
                const double shrink = 0.9 * std::pow(cap / want, p_.alpha);
                if (std::abs(u) * shrink > 1e-3 && log_phi(u * shrink).real() < std::log(1e-10)) return {-HUGE_VAL, 0.0};
                throw std::runtime_error("rough_heston_cf: Riccati too stiff to resolve; increase adams_steps");
            }
            fine = std::make_unique<detail::AdamsGrid>(p_.alpha, T_, static_cast<int>(want));
            g = fine.get();
        }
        std::vector<cd> h, f;
        detail::adams_solve(*g, c, beta, gamma, h, f);
        // int h dt and int F(h) dt = I^{1-alpha} h(T), both by the trapezoidal rule.
        cd ih = 0.5 * (h.front() + h.back()), iF = 0.5 * (f.front() + f.back());
        for (std::size_t j = 1; j + 1 < h.size(); ++j) {
            ih += h[j];
            iF += f[j];
        }
        const cd out = i * u * (rq_ * T_) + g->dt * (p_.theta * p_.lambda * ih + p_.v0 * iF);
        if (!std::isfinite(out.real()) || !std::isfinite(out.imag())) {
            throw std::runtime_error("rough_heston_cf: Riccati blew up (moment explosion or unstable step)");
        }
        return out;
    }

    // Taylor coefficients of ln phi at 0 from a 16-point trapezoidal Cauchy integral (symmetry ln phi(-conj u) =
    // conj ln phi(u) halves the work). These only set the COS truncation interval.
    void cumulants() {
        constexpr int kM = 16;
        const double var = std::max(p_.theta, p_.v0) * T_;
        const double radius = std::min(0.5, 0.2 / std::sqrt(var));
        std::array<cd, kM> val{};
        for (int j = 0; j <= kM / 4; ++j) val[static_cast<std::size_t>(j)] = log_phi(std::polar(radius, angle(j, kM)));
        for (int j = 3 * kM / 4; j < kM; ++j) val[static_cast<std::size_t>(j)] = log_phi(std::polar(radius, angle(j, kM)));
        for (int j = kM / 4 + 1; j < 3 * kM / 4; ++j) {  // theta_j in the left half plane: u = -conj(u_{M/2 - j})
            val[static_cast<std::size_t>(j)] = std::conj(val[static_cast<std::size_t>((kM / 2 - j + kM) % kM)]);
        }
        const auto coef = [&](int n) {
            cd acc{};
            for (int j = 0; j < kM; ++j) acc += val[static_cast<std::size_t>(j)] * std::polar(1.0, -n * angle(j, kM));
            return acc / (static_cast<double>(kM) * std::pow(radius, n));
        };
        c1_ = coef(1).imag();          // coefficient of u is i c1
        c2_ = -2.0 * coef(2).real();   // coefficient of u^2 is -c2 / 2
        c4_ = 24.0 * coef(4).real();   // coefficient of u^4 is c4 / 24
        if (!(c2_ > 0.0) || !std::isfinite(c1_) || !std::isfinite(c4_)) {
            throw std::runtime_error("rough_heston_cf: could not compute cumulants");
        }
    }
    static double angle(int j, int m) { return 2.0 * std::acos(-1.0) * j / m; }

    RoughHestonParams p_;
    double rq_, T_;
    detail::AdamsGrid grid_;
    double c1_ = 0, c2_ = 0, c4_ = 0;
};
}  // namespace

std::unique_ptr<LogCf> rough_heston_cf(double r, double q, const RoughHestonParams& p, double T, int adams_steps) {
    if (!(p.alpha > 0.5 && p.alpha <= 1.0) || !(p.lambda >= 0.0) || !(p.theta >= 0.0) || !(p.nu >= 0.0) ||
        !(std::fabs(p.rho) <= 1.0) || !(p.v0 >= 0.0) || !(p.theta + p.v0 > 0.0) || !(T > 0.0) || adams_steps < 2) {
        throw std::invalid_argument(
            "rough_heston_cf: need alpha in (0.5, 1], lambda, theta, nu, v0 >= 0, theta + v0 > 0, |rho| <= 1, T > 0");
    }
    return std::make_unique<RoughHestonCf>(r, q, p, T, adams_steps);
}

}  // namespace meridian::pricing
