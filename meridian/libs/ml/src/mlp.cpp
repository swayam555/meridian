#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

#include <qc/rng.hpp>

#include "meridian/ml/logistic.hpp"
#include "meridian/ml/mlp.hpp"

namespace meridian::ml {
namespace {
constexpr std::uint16_t kMlShuffle = 7, kMlInit = 8;  // core::RngPurpose values (core is not an ml dependency)
double softplus(double z) { return z > 0 ? z + std::log1p(std::exp(-z)) : std::log1p(std::exp(z)); }
}  // namespace

void Mlp::init(int n_in, const MlpConfig& cfg) {
    if (n_in < 1) throw std::invalid_argument("Mlp::init: n_in must be >= 1");
    for (const int h : cfg.hidden)
        if (h < 1) throw std::invalid_argument("Mlp::init: hidden sizes must be >= 1");
    cfg_ = cfg;
    layers_.clear();
    std::size_t off = 0;
    int in = n_in;
    std::vector<int> sizes = cfg.hidden;
    sizes.push_back(1);
    for (const int out : sizes) {
        Layer l{in, out, off, off + static_cast<std::size_t>(in) * static_cast<std::size_t>(out)};
        off = l.b_off + static_cast<std::size_t>(out);
        layers_.push_back(l);
        in = out;
    }
    p_.assign(off, 0.0);
    qc::RngStream rng(cfg.seed, 0, kMlInit);
    for (const Layer& l : layers_) {
        const double lim = cfg.act == MlpConfig::Act::Relu ? std::sqrt(6.0 / l.in) : std::sqrt(6.0 / (l.in + l.out));
        for (std::size_t k = 0; k < static_cast<std::size_t>(l.in) * static_cast<std::size_t>(l.out); ++k)
            p_[l.w_off + k] = (2.0 * rng.uniform() - 1.0) * lim;
    }
}

void Mlp::check(const Mat& X, const Vec& y) const {
    if (layers_.empty()) throw std::logic_error("Mlp: not initialised");
    if (X.cols != layers_.front().in || X.rows < 1 || static_cast<int>(y.size()) != X.rows)
        throw std::invalid_argument("Mlp: bad shapes");
}

// a[0] = input, a[l+1] = layer l output (post-activation for hidden layers, raw logit/value for the last).
void Mlp::forward(const double* x, std::vector<Vec>& a) const {
    a.resize(layers_.size() + 1);
    a[0].assign(x, x + layers_.front().in);
    for (std::size_t li = 0; li < layers_.size(); ++li) {
        const Layer& l = layers_[li];
        Vec& o = a[li + 1];
        o.resize(static_cast<std::size_t>(l.out));
        for (int r = 0; r < l.out; ++r) {
            const double* w = p_.data() + l.w_off + static_cast<std::size_t>(r) * static_cast<std::size_t>(l.in);
            double s = p_[l.b_off + static_cast<std::size_t>(r)];
            for (int c = 0; c < l.in; ++c) s += w[c] * a[li][static_cast<std::size_t>(c)];
            if (li + 1 < layers_.size()) s = cfg_.act == MlpConfig::Act::Tanh ? std::tanh(s) : std::fmax(s, 0.0);
            o[static_cast<std::size_t>(r)] = s;
        }
    }
}

double Mlp::backward(const Mat& X, const Vec& y, const int* idx, int cnt, int m, Vec& g) const {
    std::vector<Vec> a;
    std::vector<Vec> delta(layers_.size());
    double total = 0.0;
    for (int s = 0; s < cnt; ++s) {
        const int row = idx[s];
        forward(X.a.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(X.cols), a);
        const double z = a.back()[0], yi = y[static_cast<std::size_t>(row)];
        double d;
        if (cfg_.logistic_output) {
            total += softplus(z) - yi * z;
            d = (sigmoid(z) - yi) / m;
        } else {
            total += (z - yi) * (z - yi);
            d = 2.0 * (z - yi) / m;
        }
        delta.back().assign(1, d);
        for (std::size_t li = layers_.size(); li-- > 0;) {
            const Layer& l = layers_[li];
            const Vec& dl = delta[li];
            for (int r = 0; r < l.out; ++r) {
                const double dr = dl[static_cast<std::size_t>(r)];
                g[l.b_off + static_cast<std::size_t>(r)] += dr;
                double* gw = g.data() + l.w_off + static_cast<std::size_t>(r) * static_cast<std::size_t>(l.in);
                for (int c = 0; c < l.in; ++c) gw[c] += dr * a[li][static_cast<std::size_t>(c)];
            }
            if (li == 0) break;
            Vec& dp = delta[li - 1];
            dp.assign(static_cast<std::size_t>(l.in), 0.0);
            for (int r = 0; r < l.out; ++r) {
                const double* w = p_.data() + l.w_off + static_cast<std::size_t>(r) * static_cast<std::size_t>(l.in);
                for (int c = 0; c < l.in; ++c) dp[static_cast<std::size_t>(c)] += w[c] * dl[static_cast<std::size_t>(r)];
            }
            for (int c = 0; c < l.in; ++c) {  // times the activation derivative at layer li-1's output
                const double o = a[li][static_cast<std::size_t>(c)];
                dp[static_cast<std::size_t>(c)] *= cfg_.act == MlpConfig::Act::Tanh ? 1.0 - o * o : (o > 0.0 ? 1.0 : 0.0);
            }
        }
    }
    return total;
}

Vec Mlp::gradient(const Mat& X, const Vec& y) const {
    check(X, y);
    std::vector<int> idx(static_cast<std::size_t>(X.rows));
    std::iota(idx.begin(), idx.end(), 0);
    Vec g(p_.size(), 0.0);
    (void)backward(X, y, idx.data(), X.rows, X.rows, g);
    if (cfg_.l2 != 0.0)
        for (const Layer& l : layers_)
            for (std::size_t k = 0; k < static_cast<std::size_t>(l.in) * static_cast<std::size_t>(l.out); ++k)
                g[l.w_off + k] += cfg_.l2 * p_[l.w_off + k];
    return g;
}

double Mlp::loss(const Mat& X, const Vec& y) const {
    check(X, y);
    std::vector<Vec> a;
    double s = 0.0;
    for (int i = 0; i < X.rows; ++i) {
        forward(X.a.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(X.cols), a);
        const double z = a.back()[0], yi = y[static_cast<std::size_t>(i)];
        s += cfg_.logistic_output ? softplus(z) - yi * z : (z - yi) * (z - yi);
    }
    s /= X.rows;
    if (cfg_.l2 != 0.0)
        for (const Layer& l : layers_)
            for (std::size_t k = 0; k < static_cast<std::size_t>(l.in) * static_cast<std::size_t>(l.out); ++k)
                s += 0.5 * cfg_.l2 * p_[l.w_off + k] * p_[l.w_off + k];
    return s;
}

Vec Mlp::predict(const Mat& X) const {
    if (layers_.empty() || X.cols != layers_.front().in) throw std::invalid_argument("Mlp::predict: bad shape or not fitted");
    std::vector<Vec> a;
    Vec out(static_cast<std::size_t>(X.rows));
    for (int i = 0; i < X.rows; ++i) {
        forward(X.a.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(X.cols), a);
        out[static_cast<std::size_t>(i)] = cfg_.logistic_output ? sigmoid(a.back()[0]) : a.back()[0];
    }
    return out;
}

void Mlp::fit(const Mat& X, const Vec& y, const MlpConfig& cfg) {
    if (cfg.epochs < 0 || cfg.batch < 1 || !(cfg.lr > 0.0) || cfg.l2 < 0.0)
        throw std::invalid_argument("Mlp::fit: bad config");
    if (X.rows < 1 || static_cast<int>(y.size()) != X.rows) throw std::invalid_argument("Mlp::fit: bad shapes");
    init(X.cols, cfg);
    const int n = X.rows;
    Vec m1(p_.size(), 0.0), m2(p_.size(), 0.0), g(p_.size());
    std::vector<int> perm(static_cast<std::size_t>(n));
    constexpr double b1 = 0.9, b2 = 0.999, eps = 1e-8;
    double b1t = 1.0, b2t = 1.0;
    for (int e = 0; e < cfg.epochs; ++e) {
        std::iota(perm.begin(), perm.end(), 0);
        qc::RngStream rng(cfg.seed, static_cast<std::uint64_t>(e), kMlShuffle);
        for (int i = n - 1; i > 0; --i)
            std::swap(perm[static_cast<std::size_t>(i)], perm[static_cast<std::size_t>(rng.uniform_int(0, i))]);
        for (int s = 0; s < n; s += cfg.batch) {
            const int cnt = std::min(cfg.batch, n - s);
            std::fill(g.begin(), g.end(), 0.0);
            (void)backward(X, y, perm.data() + s, cnt, cnt, g);
            if (cfg.l2 != 0.0)
                for (const Layer& l : layers_)
                    for (std::size_t k = 0; k < static_cast<std::size_t>(l.in) * static_cast<std::size_t>(l.out); ++k)
                        g[l.w_off + k] += cfg.l2 * p_[l.w_off + k];
            b1t *= b1;
            b2t *= b2;
            const double c1 = 1.0 - b1t, c2 = 1.0 - b2t;
            for (std::size_t k = 0; k < p_.size(); ++k) {
                m1[k] = b1 * m1[k] + (1.0 - b1) * g[k];
                m2[k] = b2 * m2[k] + (1.0 - b2) * g[k] * g[k];
                p_[k] -= cfg.lr * (m1[k] / c1) / (std::sqrt(m2[k] / c2) + eps);
            }
        }
    }
}

}  // namespace meridian::ml
