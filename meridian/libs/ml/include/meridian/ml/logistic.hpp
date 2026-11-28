// Logistic regression by IRLS (Newton). ARCHITECTURE 6.10.
#pragma once
#include "meridian/ml/linear.hpp"

namespace meridian::ml {

// Numerically stable logistic function, element-wise.
[[nodiscard]] Vec sigmoid(const Vec& z);
[[nodiscard]] double sigmoid(double z);

struct LogitResult {
    LinearModel m;
    int iters;       // Newton steps taken
    bool converged;  // gradient of the mean negative log-likelihood (plus l2 term) <= tol in the infinity norm
};
// Minimises (1/n) sum [softplus(z_i) - y_i z_i] + (l2/2n)||w||^2 (intercept unpenalised), z = X w + b, y in {0,1}.
// Steps are halved if they do not lower the objective. On perfectly separable data with l2 = 0 the MLE does not exist: the
// weights grow until probabilities saturate, and converged is reported false whenever the fit separates every row
// strictly (the vanishing gradient then means nothing). Throws std::invalid_argument on bad shapes or labels.
[[nodiscard]] LogitResult logistic_irls(const Mat& X, const Vec& y01, double l2 = 0.0, int max_iter = 100,
                                        double tol = 1e-10);

}  // namespace meridian::ml
