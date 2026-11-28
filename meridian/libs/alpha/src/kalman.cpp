#include "meridian/alpha/kalman.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace meridian::alpha {

KalmanHedge::KalmanHedge(double delta, double obs_var, double p0)
    : q_(delta / (1.0 - delta)), r_(obs_var), p00_(p0), p11_(p0) {
    if (!(delta >= 0.0 && delta < 1.0) || !(obs_var > 0.0) || !(p0 > 0.0))
        throw std::invalid_argument("KalmanHedge: need 0 <= delta < 1, obs_var > 0, p0 > 0");
}

void KalmanHedge::reset(double alpha, double beta, double p_alpha, double p_beta) {
    if (!(p_alpha > 0.0) || !(p_beta > 0.0)) throw std::invalid_argument("KalmanHedge::reset: variances must be positive");
    s0_ = alpha, s1_ = beta, p00_ = p_alpha, p11_ = p_beta, p01_ = 0.0;
}

void KalmanHedge::update(double y, double x) {
    p00_ += q_, p11_ += q_;  // predict: s unchanged, P += Q I
    e_ = y - s0_ - s1_ * x;
    const double px0 = p00_ + p01_ * x, px1 = p01_ + p11_ * x;  // P H'
    S_ = px0 + x * px1 + r_;
    const double k0 = px0 / S_, k1 = px1 / S_;
    s0_ += k0 * e_, s1_ += k1 * e_;
    // Joseph form: P = A P A' + R K K', A = I - K H, H = (1, x).
    const double a00 = 1.0 - k0, a01 = -k0 * x, a10 = -k1, a11 = 1.0 - k1 * x;
    const double t00 = a00 * p00_ + a01 * p01_, t01 = a00 * p01_ + a01 * p11_;
    const double t10 = a10 * p00_ + a11 * p01_, t11 = a10 * p01_ + a11 * p11_;
    p00_ = t00 * a00 + t01 * a01 + r_ * k0 * k0;
    p01_ = t00 * a10 + t01 * a11 + r_ * k0 * k1;
    p11_ = t10 * a10 + t11 * a11 + r_ * k1 * k1;
    ll_ -= 0.5 * (std::log(2.0 * std::numbers::pi * S_) + e_ * e_ / S_);
    ++n_;
}

double KalmanHedge::zscore() const { return n_ == 0 ? 0.0 : e_ / std::sqrt(S_); }

}  // namespace meridian::alpha
