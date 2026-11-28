// GBT determinism: identical model and predictions for threads 1, 4, 16.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cstring>

#include "meridian/ml/gbt.hpp"

using namespace meridian::ml;

namespace {
#ifdef MERIDIAN_TSAN
constexpr int kTrees = 6, kRows = 4000;
#else
constexpr int kTrees = 25, kRows = 6000;
#endif
}  // namespace

TEST_CASE("GBT fit is bit-identical for threads 1, 4, 16 (both losses, with subsampling)") {
    constexpr int p = 50;   // kRows * p >= 200000, so the threaded histogram path really runs
    qc::RngStream rng(61, 0, 10);
    Mat X(kRows, p);
    Vec y(kRows), yb(kRows);
    for (int i = 0; i < kRows; ++i) {
        for (int j = 0; j < p; ++j) X(i, j) = rng.normal();
        const double s = X(i, 0) * X(i, 1) + X(i, 2) - 0.5 * X(i, 3) + 0.3 * rng.normal();
        y[static_cast<std::size_t>(i)] = s;
        yb[static_cast<std::size_t>(i)] = s > 0 ? 1.0 : 0.0;
    }
    for (const auto loss : {GbtConfig::Loss::Squared, GbtConfig::Loss::Logistic}) {
        std::uint64_t hash[3];
        Vec pred[3], gain[3], hist[3];
        const unsigned th[3] = {1, 4, 16};
        for (int k = 0; k < 3; ++k) {
            GbtConfig cfg;
            cfg.n_trees = kTrees;
            cfg.max_depth = 4;
            cfg.subsample = 0.8;
            cfg.seed = 12345;
            cfg.loss = loss;
            cfg.threads = th[k];
            Gbt g;
            g.fit(X, loss == GbtConfig::Loss::Squared ? y : yb, cfg);
            hash[k] = g.model_hash();
            pred[k] = g.predict(X);
            gain[k] = g.feature_gain();
            hist[k] = g.train_loss();
        }
        for (int k = 1; k < 3; ++k) {
            CHECK(hash[k] == hash[0]);
            CHECK(std::memcmp(pred[k].data(), pred[0].data(), pred[0].size() * sizeof(double)) == 0);
            CHECK(std::memcmp(gain[k].data(), gain[0].data(), gain[0].size() * sizeof(double)) == 0);
            CHECK(std::memcmp(hist[k].data(), hist[0].data(), hist[0].size() * sizeof(double)) == 0);
        }
        CHECK(hash[0] != 0);
    }
}

TEST_CASE("different seeds with subsampling give different models; same seed repeats exactly") {
    qc::RngStream rng(62, 0, 10);
    Mat X(500, 3);
    Vec y(500);
    for (int i = 0; i < 500; ++i) {
        for (int j = 0; j < 3; ++j) X(i, j) = rng.normal();
        y[static_cast<std::size_t>(i)] = X(i, 0) + 0.5 * rng.normal();
    }
    GbtConfig cfg;
    cfg.n_trees = 10;
    cfg.subsample = 0.5;
    Gbt a, b, c;
    a.fit(X, y, cfg);
    b.fit(X, y, cfg);
    cfg.seed = 2;
    c.fit(X, y, cfg);
    CHECK(a.model_hash() == b.model_hash());
    CHECK(a.model_hash() != c.model_hash());
}
