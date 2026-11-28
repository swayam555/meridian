// Linear models: standardizer, ridge, elastic net (cyclic coordinate descent), RLS. ARCHITECTURE 6.10.
// All matrices are row-major numerics::Mat with rows = samples. Every model has an unpenalised intercept.
#pragma once
#include <span>

#include <meridian/numerics/linalg.hpp>

namespace meridian::ml {

using numerics::Mat;
using numerics::Vec;

// Column means and population standard deviations (1/n). A constant column gets sd = 1, so transform() never divides
// by zero. fit() throws std::invalid_argument on an empty or non-finite matrix.
struct Standardizer {
    Vec mean, sd;
    void fit(const Mat& X);
    [[nodiscard]] Mat transform(const Mat& X) const;  // (x - mean) / sd; throws on a column-count mismatch
};

struct LinearModel {
    Vec w;
    double b = 0.0;
    [[nodiscard]] Vec predict(const Mat& X) const;  // X w + b; throws std::invalid_argument on a shape mismatch
};

// min_{w,b} ||y - X w - b||^2 + lambda ||w||^2 (b unpenalised), by Cholesky on the centred normal equations.
// lambda = 0 is OLS and needs full column rank. Throws std::invalid_argument on bad shapes, lambda < 0 or a singular
// system (raise lambda).
[[nodiscard]] LinearModel ridge(const Mat& X, const Vec& y, double lambda);

struct LassoResult {
    LinearModel m;
    int iters;            // full coordinate sweeps
    double kkt_violation; // max over coordinates, recomputed from scratch at the returned solution
};
// Elastic net with the glmnet scaling:  min (1/2n) ||y - X w - b||^2 + lambda (a ||w||_1 + (1-a)/2 ||w||^2),
// a = l1_ratio in [0,1]. (So l1_ratio = 0 equals ridge(X, y, n * lambda).) Columns need not be standardised.
// Cyclic sweeps over columns 0..p-1 in that fixed order; stops when kkt_violation <= tol or after max_iter sweeps.
// lambda >= max_j |x_j' (y - mean y)| / (n a) gives the all-zero solution exactly.
[[nodiscard]] LassoResult elastic_net(const Mat& X, const Vec& y, double lambda, double l1_ratio, double tol = 1e-10,
                                      int max_iter = 100000);

// Recursive least squares with exponential forgetting. P0 = delta * I (so a prior ridge of 1/delta on w; add a
// constant column for an intercept). Throws std::invalid_argument on a bad constructor argument or a size mismatch.
class Rls {
  public:
    explicit Rls(int dim, double lambda_forget = 1.0, double delta = 1e6);
    void update(std::span<const double> x, double y);
    [[nodiscard]] const Vec& w() const { return w_; }
    [[nodiscard]] const Mat& P() const { return P_; }

  private:
    double lam_;
    Vec w_;
    Mat P_;
    Vec k_, px_;
};

}  // namespace meridian::ml
