// Kalman filter for a time-varying hedge ratio y_t = alpha_t + beta_t x_t + v_t (Chan 2013): state (alpha, beta) is a
// random walk with covariance Q = delta / (1 - delta) I, observation noise R = obs_var. 2 x 2, no heap.
#pragma once
#include <cstdint>

namespace meridian::alpha {

class KalmanHedge {
  public:
    // 0 <= delta < 1, obs_var > 0, p0 > 0 (initial state variance; state starts at (0, 0)). Throws std::invalid_argument.
    KalmanHedge(double delta, double obs_var, double p0 = 1e3);

    // predict (P += Q), innovation e = y - alpha - beta x with variance S = H P H' + R, gain, Joseph-form update.
    void update(double y, double x);
    // Restarts from a given state with covariance diag(p_alpha, p_beta) (warm start from an OLS fit).
    void reset(double alpha, double beta, double p_alpha, double p_beta);

    [[nodiscard]] double alpha() const { return s0_; }
    [[nodiscard]] double beta() const { return s1_; }
    [[nodiscard]] double innovation() const { return e_; }      // of the last update (before the state moved)
    [[nodiscard]] double innovation_var() const { return S_; }  // S of the last update
    [[nodiscard]] double zscore() const;                        // innovation / sqrt(S); 0 before the first update
    [[nodiscard]] double log_likelihood() const { return ll_; } // sum of -(ln(2 pi S) + e^2 / S) / 2
    [[nodiscard]] std::int64_t steps() const { return n_; }

  private:
    double q_, r_;
    double s0_ = 0.0, s1_ = 0.0;
    double p00_, p01_ = 0.0, p11_;
    double e_ = 0.0, S_ = 0.0, ll_ = 0.0;
    std::int64_t n_ = 0;
};

}  // namespace meridian::alpha
