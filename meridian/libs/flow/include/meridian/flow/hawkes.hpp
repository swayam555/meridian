// Multivariate Hawkes process with exponential kernels: exact simulation, likelihood, EM calibration.
// Moved from orderflow-lab (ofl/hawkes). Times are in seconds, rates in 1/s.
#pragma once
#include <span>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/numerics/linalg.hpp"

namespace meridian::flow {

// lambda_i(t) = mu_i + sum_j sum_{t^j_k<t} alpha_ij exp(-beta_ij (t - t^j_k)).
struct HawkesParams {
    std::vector<double> mu;
    numerics::Mat alpha, beta;
    [[nodiscard]] int dim() const noexcept { return static_cast<int>(mu.size()); }
    // Throws std::invalid_argument on size mismatch, mu<=0, alpha<0, beta<=0, or spectral radius of alpha/beta >= 1.
    void validate() const;
};
// Branching matrix G_ij = alpha_ij / beta_ij (dimensionless).
[[nodiscard]] numerics::Mat branching_matrix(const HawkesParams& p);
// Stationary mean rates (I - alpha/beta)^{-1} mu. Throws std::invalid_argument if the spectral radius is >= 1.
[[nodiscard]] numerics::Vec hawkes_stationary_mean(const HawkesParams& p);
// mu = (I-G) lambda_bar, alpha = G .* beta. Throws if rho(G)>=1 or any mu_i <= 0.
[[nodiscard]] HawkesParams params_from_rates(const numerics::Mat& G, const numerics::Mat& beta,
                                             std::span<const double> lambda_bar);
// G = G_shape * (target / rho(G_shape)), then params_from_rates. Requires 0 <= target < 1.
[[nodiscard]] HawkesParams with_branching_ratio(const numerics::Mat& G_shape, const numerics::Mat& beta,
                                                std::span<const double> lambda_bar, double target);

// Recursive intensity state. S_ij = sum over past type-j events of alpha_ij exp(-beta_ij (t - t_k)).
class HawkesState {
  public:
    explicit HawkesState(const HawkesParams& p);
    void decay_to(double t) noexcept;  // precondition t >= time()
    void add_event(int j) noexcept;    // a type-j event at the current time()
    [[nodiscard]] double intensity(int i) const noexcept;
    [[nodiscard]] double total_intensity() const noexcept;
    [[nodiscard]] double time() const noexcept { return t_; }
    // Integral of lambda_i over (t, t+dt] assuming no events in between.
    [[nodiscard]] double compensator(int i, double dt) const noexcept;
    [[nodiscard]] const HawkesParams& params() const noexcept { return p_; }

  private:
    HawkesParams p_;
    std::vector<double> S_;
    double t_ = 0.0;
};

struct HawkesEvent {
    double t;
    int type;
};

// Exact Ogata thinning on [0, T]; draw order per proposal: exponential, uniform (accept), uniform (type).
[[nodiscard]] std::vector<HawkesEvent> simulate_hawkes(const HawkesParams& p, double T, qc::RngStream& rng);
// The same draws, split into one sorted time vector per dimension.
[[nodiscard]] std::vector<std::vector<double>> hawkes_simulate(const HawkesParams& p, double T, qc::RngStream& rng);
// Per-dimension times merged into one time-ordered event list (equal times: lower dimension first).
[[nodiscard]] std::vector<HawkesEvent> merge_events(const std::vector<std::vector<double>>& times);
// Log-likelihood of events (sorted, in (0,T]) on [0,T].
[[nodiscard]] double hawkes_loglik(const HawkesParams& p, std::span<const HawkesEvent> events, double T);
// Per-dimension compensator increments between consecutive same-type events (first from 0); Exp(1) under the model.
[[nodiscard]] std::vector<std::vector<double>> rescaled_interarrivals(const HawkesParams& p,
                                                                      std::span<const HawkesEvent> events, double T);
// rescaled_interarrivals of one dimension.
[[nodiscard]] std::vector<double> hawkes_residuals(const HawkesParams& p,
                                                   const std::vector<std::vector<double>>& times, int dim);

struct EmOptions {
    int max_iter = 500;
    double rel_tol = 1e-10;
};
struct EmResult {
    HawkesParams params;
    std::vector<double> loglik_trace;
    int iterations = 0;
    bool converged = false;
};
struct EmStep {
    HawkesParams params;
    double loglik;  // at the parameters passed in
};
// One EM step with beta fixed (no precondition checks).
[[nodiscard]] EmStep em_step(std::span<const HawkesEvent> events, double T, const HawkesParams& p);
// EM with beta known (Veen & Schoenberg 2008, recursive form). Throws std::invalid_argument if events are
// unsorted or outside (0,T], or any dimension has < 10 events.
[[nodiscard]] EmResult fit_em(std::span<const HawkesEvent> events, double T, const numerics::Mat& beta,
                              const HawkesParams& init, const EmOptions& opt = {});
// mu_i = 0.5 N_i/T, alpha_ij = 0.1 beta_ij.
[[nodiscard]] HawkesParams default_em_init(std::span<const HawkesEvent> events, double T, const numerics::Mat& beta);

struct HawkesFit {
    HawkesParams p;
    double loglik = 0.0;
    int iters = 0;  // EM iterations of the final fit
    bool converged = false;
};
// beta unknown: ONE decay rate shared by all (i,j) is estimated by maximising the EM profile log-likelihood
// (log grid then golden section); mu and alpha come from EM at that beta. For known or non-uniform beta use fit_em.
[[nodiscard]] HawkesFit hawkes_fit_em(const std::vector<std::vector<double>>& times, double T, int dims,
                                      int max_iter = 500);

}  // namespace meridian::flow
