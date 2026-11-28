// Canonical leak test (WORKPLAN WP-09 row, owned here): logistic regression on pure-noise features with overlapping
// horizon-20 labels must score purged-CV AUC 0.50. The unpurged / shuffled numbers are only printed.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

#include <meridian/eval/cv.hpp>
#include <meridian/testing/soft.hpp>

#include "meridian/ml/gbt.hpp"
#include "meridian/ml/logistic.hpp"
#include "meridian/ml/metrics.hpp"

using namespace meridian::ml;
namespace ev = meridian::eval;

namespace {
constexpr int kHorizon = 20;

struct Sample {
    Mat X;
    Vec y;
    std::vector<ev::Interval> iv;
};

// Labels: sign of the next-20-bar return of an iid random walk (so label i spans [i, i + 20]); features are noise
// independent of the price path. ar = 0 gives iid features; ar close to 1 gives slowly varying ones.
Sample make(int T, int p, double ar, std::uint64_t seed) {
    qc::RngStream rp(seed, 1, 10), rf(seed, 2, 10);
    std::vector<double> r(static_cast<std::size_t>(T));
    for (double& v : r) v = rp.normal();
    const int n = T - kHorizon;
    Sample s{Mat(n, p), Vec(static_cast<std::size_t>(n)), {}};
    std::vector<double> f(static_cast<std::size_t>(p), 0.0);
    const double inno = std::sqrt(1.0 - ar * ar);
    double acc = 0;
    for (int j = 1; j <= kHorizon; ++j) acc += r[static_cast<std::size_t>(j)];
    for (int i = 0; i < n; ++i) {
        s.y[static_cast<std::size_t>(i)] = acc > 0 ? 1.0 : 0.0;
        s.iv.push_back({i, i + kHorizon});
        if (i + kHorizon + 1 < T) acc += r[static_cast<std::size_t>(i + kHorizon + 1)] - r[static_cast<std::size_t>(i + 1)];
        for (int j = 0; j < p; ++j) {
            f[static_cast<std::size_t>(j)] = ar * f[static_cast<std::size_t>(j)] + inno * rf.normal();
            s.X(i, j) = f[static_cast<std::size_t>(j)];
        }
    }
    return s;
}

Mat rows(const Mat& X, const std::vector<std::int64_t>& idx) {
    Mat o(static_cast<int>(idx.size()), X.cols);
    for (std::size_t k = 0; k < idx.size(); ++k)
        for (int j = 0; j < X.cols; ++j) o(static_cast<int>(k), j) = X(static_cast<int>(idx[k]), j);
    return o;
}
Vec pick(const Vec& y, const std::vector<std::int64_t>& idx) {
    Vec o;
    for (const auto i : idx) o.push_back(y[static_cast<std::size_t>(i)]);
    return o;
}

template <class Fit>
double cv_auc(const Sample& s, const std::vector<ev::Split>& splits, const Fit& fit) {
    double sum = 0;
    for (const auto& sp : splits) sum += auc(fit(rows(s.X, sp.train), pick(s.y, sp.train), rows(s.X, sp.test)), pick(s.y, sp.test));
    return sum / static_cast<double>(splits.size());
}
Vec logit_fit(const Mat& Xtr, const Vec& ytr, const Mat& Xte) { return logistic_irls(Xtr, ytr, 1.0).m.predict(Xte); }
Vec gbt_fit(const Mat& Xtr, const Vec& ytr, const Mat& Xte) {
    GbtConfig c;
    c.loss = GbtConfig::Loss::Logistic;
    c.n_trees = 40;
    c.max_depth = 6;
    c.min_child = 3;
    c.eta = 0.3;
    Gbt g;
    g.fit(Xtr, ytr, c);
    return g.predict(Xte);
}
}  // namespace

TEST_CASE("purged CV AUC of a logistic model on noise features with overlapping labels is 0.50") {
    constexpr int seeds = 20, T = 10000, k = 5;
    double sum_purged = 0, sum_plain = 0;
    for (int s = 0; s < seeds; ++s) {
        const Sample d = make(T, 5, 0.0, 1000 + static_cast<std::uint64_t>(s));
        sum_purged += cv_auc(d, ev::purged_kfold(d.iv, k, 0.01), logit_fit);
        std::vector<ev::Interval> point;   // no look-ahead interval: plain contiguous K-fold
        for (std::size_t i = 0; i < d.iv.size(); ++i) point.push_back({static_cast<std::int64_t>(i), static_cast<std::int64_t>(i)});
        sum_plain += cv_auc(d, ev::purged_kfold(point, k, 0.0), logit_fit);
    }
    const double purged = sum_purged / seeds, plain = sum_plain / seeds;
    std::printf("logistic, iid noise features, mean over %d seeds: purged+embargo AUC = %.4f, unpurged AUC = %.4f\n", seeds,
                purged, plain);
    CHECK(std::fabs(purged - 0.5) <= 0.03);                                      // hard backstop
    meridian::testing::soft_near("soft_purged_cv_noise_auc", purged, 0.5, 0.01);  // research [S]
    meridian::testing::soft_true("soft_unpurged_reported", true, "unpurged AUC printed only");
}

TEST_CASE("slowly varying noise features: a deep GBT with shuffled K-fold leaks, purged CV does not (printed only)") {
    constexpr int seeds = 3, T = 4000, k = 5;
    double purged = 0, shuffled = 0;
    for (int s = 0; s < seeds; ++s) {
        const Sample d = make(T, 5, 0.995, 2000 + static_cast<std::uint64_t>(s));
        purged += cv_auc(d, ev::purged_kfold(d.iv, k, 0.01), gbt_fit);
        const auto n = static_cast<std::int64_t>(d.iv.size());
        std::vector<std::int64_t> perm(static_cast<std::size_t>(n));
        std::iota(perm.begin(), perm.end(), std::int64_t{0});
        qc::RngStream rng(2000 + static_cast<std::uint64_t>(s), 3, 7);
        for (std::int64_t i = n - 1; i > 0; --i) std::swap(perm[static_cast<std::size_t>(i)], perm[static_cast<std::size_t>(rng.uniform_int(0, i))]);
        std::vector<ev::Split> sh(k);
        for (std::int64_t q = 0; q < n; ++q) {
            const int f = static_cast<int>(q % k);
            for (int g = 0; g < k; ++g) (g == f ? sh[static_cast<std::size_t>(g)].test : sh[static_cast<std::size_t>(g)].train).push_back(perm[static_cast<std::size_t>(q)]);
        }
        shuffled += cv_auc(d, sh, gbt_fit);
    }
    std::printf("GBT, AR(0.995) noise features, mean over %d seeds: purged AUC = %.4f, shuffled (leaky) AUC = %.4f\n", seeds,
                purged / seeds, shuffled / seeds);
    CHECK(std::isfinite(purged));
    CHECK(std::isfinite(shuffled));
    meridian::testing::soft_true("soft_shuffled_cv_inflated", shuffled / seeds > purged / seeds + 0.05, "leak visible");
}
