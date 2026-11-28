// Total variance surface (linear in T between SVI slices) and Dupire local variance.
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "meridian/pricing/local_vol.hpp"

namespace meridian::pricing {

TotalVarianceSurface::TotalVarianceSurface(std::vector<double> T, std::vector<SviRaw> slices)
    : T_(std::move(T)), s_(std::move(slices)) {
    if (T_.empty() || T_.size() != s_.size()) throw std::invalid_argument("TotalVarianceSurface: T and slices must match");
    if (!(T_[0] > 0.0)) throw std::invalid_argument("TotalVarianceSurface: T must be positive");
    for (std::size_t i = 1; i < T_.size(); ++i) {
        if (!(T_[i] > T_[i - 1])) throw std::invalid_argument("TotalVarianceSurface: T must be strictly ascending");
    }
}

TotalVarianceSurface::Seg TotalVarianceSurface::locate(double T) const {
    if (T <= T_[0] || T_.size() == 1) return {0, 0, T / T_[0], 0.0, 1.0 / T_[0], 0.0};
    const std::size_t hi = std::min<std::size_t>(std::upper_bound(T_.begin(), T_.end(), T) - T_.begin(), T_.size() - 1);
    const std::size_t lo = hi - 1;
    const double dT = T_[hi] - T_[lo];
    return {lo, hi, (T_[hi] - T) / dT, (T - T_[lo]) / dT, -1.0 / dT, 1.0 / dT};
}

namespace {
template <class F>
double blend(const std::vector<SviRaw>& s, const std::size_t lo, const std::size_t hi, double wl, double wh, F f) {
    return lo == hi ? wl * f(s[lo]) : wl * f(s[lo]) + wh * f(s[hi]);
}
}  // namespace

double TotalVarianceSurface::w(double k, double T) const {
    const Seg g = locate(T);
    return blend(s_, g.lo, g.hi, g.wlo, g.whi, [&](const SviRaw& p) { return svi_w(p, k); });
}
double TotalVarianceSurface::dw_dT(double k, double T) const {
    const Seg g = locate(T);
    return blend(s_, g.lo, g.hi, g.dlo, g.dhi, [&](const SviRaw& p) { return svi_w(p, k); });
}
double TotalVarianceSurface::dw_dk(double k, double T) const {
    const Seg g = locate(T);
    return blend(s_, g.lo, g.hi, g.wlo, g.whi, [&](const SviRaw& p) { return svi_dw(p, k); });
}
double TotalVarianceSurface::d2w_dk2(double k, double T) const {
    const Seg g = locate(T);
    return blend(s_, g.lo, g.hi, g.wlo, g.whi, [&](const SviRaw& p) { return svi_d2w(p, k); });
}

double dupire_local_var(const TotalVarianceSurface& s, double k, double T) {
    if (!(T > 0.0)) throw std::invalid_argument("dupire_local_var: T must be positive");
    const double w = s.w(k, T), w1 = s.dw_dk(k, T), w2 = s.d2w_dk2(k, T), wT = s.dw_dT(k, T);
    if (!(w > 0.0)) return std::numeric_limits<double>::quiet_NaN();
    const double den = 1.0 - k / w * w1 + 0.25 * (-0.25 - 1.0 / w + k * k / (w * w)) * w1 * w1 + 0.5 * w2;
    if (!(den > 0.0)) return std::numeric_limits<double>::quiet_NaN();
    return wT / den;
}

}  // namespace meridian::pricing
