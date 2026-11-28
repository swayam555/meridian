#include <cmath>
#include <cstring>
#include <stdexcept>

#include <qc/rng.hpp>

#include "meridian/ml/gbt.hpp"
#include "meridian/ml/logistic.hpp"

namespace meridian::ml {
namespace {
constexpr std::uint16_t kMlShuffle = 7;  // core::RngPurpose::MlShuffle (core is not an ml dependency)

struct Fnv {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    void bytes(const void* p, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ULL;
    }
    void u64(std::uint64_t v) { bytes(&v, 8); }
    void f64(double v) {
        std::uint64_t u;
        std::memcpy(&u, &v, 8);
        u64(u);
    }
};

double walk(const std::vector<GbtNode>& t, const double* x) {
    int i = 0;
    while (t[static_cast<std::size_t>(i)].feature >= 0) {
        const GbtNode& n = t[static_cast<std::size_t>(i)];
        i = x[n.feature] < n.threshold ? n.left : n.right;
    }
    return t[static_cast<std::size_t>(i)].value;
}
}  // namespace

void Gbt::fit(const Mat& X, const Vec& y, const GbtConfig& cfg) {
    const int n = X.rows;
    if (n < 1 || X.cols < 1 || static_cast<int>(y.size()) != n) throw std::invalid_argument("Gbt::fit: bad shapes");
    if (cfg.n_trees < 0 || cfg.max_depth < 0 || cfg.min_child < 1 || !(cfg.eta > 0.0) || !(cfg.lambda >= 0.0) ||
        !(cfg.gamma >= 0.0) || !(cfg.subsample > 0.0 && cfg.subsample <= 1.0) || cfg.threads < 1)
        throw std::invalid_argument("Gbt::fit: bad config");
    const bool logistic = cfg.loss == GbtConfig::Loss::Logistic;
    double ybar = 0.0;
    for (const double v : y) {
        if (!std::isfinite(v) || (logistic && v != 0.0 && v != 1.0)) throw std::invalid_argument("Gbt::fit: bad label");
        ybar += v;
    }
    ybar /= n;
    const detail::Binned B = detail::make_bins(X, cfg.max_bins);
    cfg_ = cfg;
    p_ = X.cols;
    trees_.clear();
    loss_hist_.clear();
    gain_.assign(static_cast<std::size_t>(p_), 0.0);
    if (logistic) {
        const double c = std::fmin(std::fmax(ybar, 1e-6), 1.0 - 1e-6);
        base_ = std::log(c / (1.0 - c));
    } else {
        base_ = ybar;
    }
    const auto un = static_cast<std::size_t>(n);
    Vec F(un, base_), g(un), h(un);
    std::vector<int> rows;
    for (int t = 0; t < cfg.n_trees; ++t) {
        for (std::size_t i = 0; i < un; ++i) {
            if (logistic) {
                const double p = sigmoid(F[i]);
                g[i] = p - y[i];
                h[i] = std::fmax(p * (1.0 - p), 1e-16);
            } else {
                g[i] = F[i] - y[i];
                h[i] = 1.0;
            }
        }
        rows.clear();
        if (cfg.subsample >= 1.0) {
            for (int i = 0; i < n; ++i) rows.push_back(i);
        } else {
            qc::RngStream rng(cfg.seed, static_cast<std::uint64_t>(t), kMlShuffle);
            for (int i = 0; i < n; ++i)
                if (rng.uniform() < cfg.subsample) rows.push_back(i);
            if (rows.empty()) rows.push_back(0);
        }
        trees_.push_back(detail::grow_tree(B, rows, g, h, cfg, gain_));
        const auto& tree = trees_.back();
        double loss = 0.0;
        for (int i = 0; i < n; ++i) {
            F[static_cast<std::size_t>(i)] += walk(tree, X.a.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(p_));
            const double f = F[static_cast<std::size_t>(i)], yi = y[static_cast<std::size_t>(i)];
            if (logistic) loss += (f > 0 ? f + std::log1p(std::exp(-f)) : std::log1p(std::exp(f))) - yi * f;
            else loss += (f - yi) * (f - yi);
        }
        loss_hist_.push_back(loss / n);
    }
}

double Gbt::raw_row(std::span<const double> x) const {
    if (static_cast<int>(x.size()) != p_) throw std::invalid_argument("Gbt: feature count mismatch");
    double f = base_;
    for (const auto& t : trees_) f += walk(t, x.data());
    return f;
}

double Gbt::predict_row(std::span<const double> x) const {
    const double f = raw_row(x);
    return cfg_.loss == GbtConfig::Loss::Logistic ? sigmoid(f) : f;
}

Vec Gbt::predict(const Mat& X) const {
    if (X.cols != p_) throw std::invalid_argument("Gbt::predict: column mismatch");
    Vec out(static_cast<std::size_t>(X.rows));
    for (int i = 0; i < X.rows; ++i)
        out[static_cast<std::size_t>(i)] =
            predict_row(std::span<const double>(X.a.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(p_), static_cast<std::size_t>(p_)));
    return out;
}

std::uint64_t Gbt::model_hash() const {
    Fnv f;
    f.u64(static_cast<std::uint64_t>(p_));
    f.f64(base_);
    f.u64(trees_.size());
    for (const auto& t : trees_) {
        f.u64(t.size());
        for (const GbtNode& n : t) {
            f.u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(n.feature)));
            f.f64(n.threshold);
            f.u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(n.left)));
            f.u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(n.right)));
            f.f64(n.value);
        }
    }
    return f.h;
}

}  // namespace meridian::ml
