// Tiny fully-connected network with hand-coded backprop and Adam. ARCHITECTURE 6.10.
#pragma once
#include <cstdint>
#include <vector>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

struct MlpConfig {
    std::vector<int> hidden = {16};
    enum class Act { Tanh, Relu } act = Act::Tanh;
    double lr = 1e-3, l2 = 0.0;
    int epochs = 50, batch = 64;
    std::uint64_t seed = 1;
    bool logistic_output = false;
};

// Layers: input -> hidden... -> 1 (linear output). Loss = mean squared error, or mean logloss on the output logit when
// logistic_output is set, plus 0.5 * l2 * sum(W^2) (weights, not biases). params() is the flat vector
// [W0 (row-major, out x in), b0, W1, b1, ...]. Streams: init uses RngPurpose::MlInit (8), shuffling MlShuffle (7).
class Mlp {
  public:
    // Builds the layers and draws the initial parameters (Glorot-uniform for tanh, He-uniform for relu, zero biases).
    void init(int n_in, const MlpConfig& cfg);
    // init() then `epochs` epochs of Adam (beta 0.9/0.999, eps 1e-8) over mini-batches of a seeded permutation of the
    // rows (the last batch of an epoch may be smaller). Throws std::invalid_argument on bad shapes or config.
    void fit(const Mat& X, const Vec& y, const MlpConfig& cfg);
    // Regression: the output; logistic_output: the probability sigmoid(output).
    [[nodiscard]] Vec predict(const Mat& X) const;
    [[nodiscard]] double loss(const Mat& X, const Vec& y) const;
    // Exact gradient of loss() w.r.t. params() over all rows (for the gradient check).
    [[nodiscard]] Vec gradient(const Mat& X, const Vec& y) const;
    [[nodiscard]] Vec& params() { return p_; }
    [[nodiscard]] const Vec& params() const { return p_; }

  private:
    struct Layer { int in, out; std::size_t w_off, b_off; };
    MlpConfig cfg_;
    std::vector<Layer> layers_;
    Vec p_;
    void forward(const double* x, std::vector<Vec>& a) const;
    // Adds the gradient of sum_i loss_i / m for rows idx[0..cnt) into g; returns that sum of per-row losses.
    double backward(const Mat& X, const Vec& y, const int* idx, int cnt, int m, Vec& g) const;
    void check(const Mat& X, const Vec& y) const;
};

}  // namespace meridian::ml
