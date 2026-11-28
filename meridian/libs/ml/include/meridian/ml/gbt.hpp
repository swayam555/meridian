// Histogram gradient boosting (XGBoost-style second-order trees on quantile bins). ARCHITECTURE 6.10.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

#include "meridian/ml/linear.hpp"

namespace meridian::ml {

struct GbtConfig {
    int n_trees = 200, max_depth = 4, max_bins = 64, min_child = 20;   // min_child = minimum rows per child
    double eta = 0.05, lambda = 1.0, gamma = 0.0, subsample = 1.0;
    enum class Loss { Squared, Logistic } loss = Loss::Squared;
    std::uint64_t seed = 1;
    unsigned threads = 1;   // result is bit-identical for every value
};

// One tree node. Internal: row goes left iff x[feature] < threshold. Leaf: feature = -1, value includes eta.
struct GbtNode {
    int feature = -1;
    double threshold = 0.0;
    int left = -1, right = -1;
    double value = 0.0;
};

// Squared loss: g = F - y, h = 1, F0 = mean(y). Logistic: y in {0,1}, g = p - y, h = p (1 - p), F0 = logit(mean y).
// Splitting gain = 1/2 [GL^2/(HL+lambda) + GR^2/(HR+lambda) - G^2/(H+lambda)] - gamma, taken only if > 0; leaf =
// -eta G/(H+lambda). Trees grow level by level; ties go to the lowest feature, then the lowest bin. Row subsampling
// uses stream (seed, tree, MlShuffle), independent of `threads`.
class Gbt {
  public:
    void fit(const Mat& X, const Vec& y, const GbtConfig& cfg);   // throws std::invalid_argument on bad input
    [[nodiscard]] Vec predict(const Mat& X) const;                // Squared: F(x); Logistic: sigmoid(F(x))
    [[nodiscard]] double predict_row(std::span<const double> x) const;
    [[nodiscard]] double raw_row(std::span<const double> x) const;   // F(x), the margin for both losses
    [[nodiscard]] std::uint64_t model_hash() const;               // FNV-1a 64 over every node's bits
    [[nodiscard]] std::vector<double> feature_gain() const { return gain_; }   // summed split gains per feature
    // Training loss after tree 0, 1, ...: mean squared error, or mean logloss.
    [[nodiscard]] const std::vector<double>& train_loss() const { return loss_hist_; }
    [[nodiscard]] int n_trees() const { return static_cast<int>(trees_.size()); }
    [[nodiscard]] const std::vector<std::vector<GbtNode>>& trees() const { return trees_; }

  private:
    GbtConfig cfg_;
    int p_ = 0;
    double base_ = 0.0;
    std::vector<std::vector<GbtNode>> trees_;
    std::vector<double> gain_, loss_hist_;
};

namespace detail {
// Quantile bins. thr[f] ascending; bin(x) = #{t in thr[f] : t <= x}, so "bin <= b" is the same as "x < thr[f][b]".
// At most max_bins (<= 256) bins per feature; features with <= max_bins distinct values get one bin per value.
struct Binned {
    int n = 0, p = 0;
    std::vector<std::uint8_t> bins;          // column-major: bins[f * n + i]
    std::vector<std::vector<double>> thr;    // per feature
    [[nodiscard]] int n_bins(int f) const { return static_cast<int>(thr[static_cast<std::size_t>(f)].size()) + 1; }
};
[[nodiscard]] Binned make_bins(const Mat& X, int max_bins);   // throws std::invalid_argument on non-finite values

struct HistBin { double g = 0, h = 0; std::int32_t n = 0; };
inline constexpr int kHistStride = 256;
// Histograms of the rows `rows` for every feature into out[f * kHistStride + b] (out is resized and zeroed for the
// used bins). Features are split across `threads` workers when the work is big enough; sums run in `rows` order, so
// the result does not depend on `threads`.
void build_hist(const Binned& B, std::span<const int> rows, std::span<const double> g, std::span<const double> h,
                std::vector<HistBin>& out, unsigned threads);

struct Split { int feature = -1, bin = -1; double gain = 0.0; };
// Best split of feature f from its histogram (strict > over bins, so the lowest bin wins ties).
[[nodiscard]] Split best_split_feature(const HistBin* hist, int nb, int f, double G, double H, std::int64_t N,
                                       const GbtConfig& cfg);
// Grows one tree on `rows` (reordered in place). Adds split gains to gain[f].
[[nodiscard]] std::vector<GbtNode> grow_tree(const Binned& B, std::vector<int>& rows, std::span<const double> g,
                                             std::span<const double> h, const GbtConfig& cfg,
                                             std::vector<double>& gain);
}  // namespace detail

}  // namespace meridian::ml
