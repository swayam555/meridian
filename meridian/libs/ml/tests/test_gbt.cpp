// Histogram GBT: fit quality, monotone training loss, binning invariants.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/ml/gbt.hpp"
#include "meridian/ml/logistic.hpp"
#include "meridian/ml/metrics.hpp"

using namespace meridian::ml;

TEST_CASE("squared loss: y = x0^2 + noise, train MSE falls with every tree, test R2 > 0.9") {
    constexpr int n = 3000, ntr = 2000, p = 3;
    qc::RngStream rng(51, 0, 10);
    Mat X(n, p);
    Vec y(n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < p; ++j) X(i, j) = 4.0 * rng.uniform() - 2.0;
        y[static_cast<std::size_t>(i)] = X(i, 0) * X(i, 0) + 0.2 * rng.normal();
    }
    Mat Xtr(ntr, p), Xte(n - ntr, p);
    Vec ytr(y.begin(), y.begin() + ntr), yte(y.begin() + ntr, y.end());
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < p; ++j) (i < ntr ? Xtr(i, j) : Xte(i - ntr, j)) = X(i, j);
    GbtConfig cfg;
    cfg.n_trees = 150;
    cfg.max_depth = 3;
    cfg.eta = 0.1;
    Gbt g;
    g.fit(Xtr, ytr, cfg);
    const auto& L = g.train_loss();
    REQUIRE(L.size() == 150);
    for (std::size_t t = 1; t < L.size(); ++t) CHECK(L[t] <= L[t - 1] + 1e-12);
    CHECK(L.back() < L.front());
    // Margin: the noise-limited R2 is 1 - 0.04/1.46 = 0.973, the threshold 0.9 leaves a wide gap.
    CHECK(r2(g.predict(Xte), yte) > 0.9);
    const auto gain = g.feature_gain();
    CHECK(gain[0] > 20.0 * (gain[1] + gain[2] + 1e-9));
}

TEST_CASE("logistic loss: XOR-like data reaches AUC > 0.95 where a linear model cannot") {
    constexpr int n = 4000, ntr = 3000, p = 4;
    qc::RngStream rng(52, 0, 10);
    Mat X(n, p);
    Vec y(n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < p; ++j) X(i, j) = 2.0 * rng.uniform() - 1.0;
        y[static_cast<std::size_t>(i)] = X(i, 0) * X(i, 1) + 0.05 * rng.normal() > 0 ? 1.0 : 0.0;
    }
    Mat Xtr(ntr, p), Xte(n - ntr, p);
    Vec ytr(y.begin(), y.begin() + ntr), yte(y.begin() + ntr, y.end());
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < p; ++j) (i < ntr ? Xtr(i, j) : Xte(i - ntr, j)) = X(i, j);
    GbtConfig cfg;
    cfg.loss = GbtConfig::Loss::Logistic;
    cfg.n_trees = 150;
    cfg.max_depth = 3;
    cfg.eta = 0.2;
    Gbt g;
    g.fit(Xtr, ytr, cfg);
    const Vec p_te = g.predict(Xte);
    CHECK(auc(p_te, yte) > 0.95);
    CHECK(*std::min_element(p_te.begin(), p_te.end()) >= 0.0);
    CHECK(*std::max_element(p_te.begin(), p_te.end()) <= 1.0);
    const LogitResult lin = logistic_irls(Xtr, ytr);
    CHECK(auc(lin.m.predict(Xte), yte) < 0.65);  // XOR has no linear signal
    const auto& L = g.train_loss();
    CHECK(L.back() < 0.5 * L.front());
}

TEST_CASE("binning: bin <= b iff x < thr[b]; few distinct values get one bin each; constants have one bin") {
    qc::RngStream rng(53, 0, 10);
    Mat X(1000, 3);
    for (int i = 0; i < 1000; ++i) {
        X(i, 0) = rng.normal();
        X(i, 1) = static_cast<double>(rng.uniform_int(0, 4));
        X(i, 2) = 7.0;
    }
    const auto B = detail::make_bins(X, 32);
    CHECK(B.n_bins(0) <= 32);
    CHECK(B.n_bins(1) == 5);
    CHECK(B.n_bins(2) == 1);
    for (int f = 0; f < 2; ++f)
        for (int i = 0; i < 1000; ++i) {
            const int b = B.bins[static_cast<std::size_t>(f) * 1000 + static_cast<std::size_t>(i)];
            const auto& thr = B.thr[static_cast<std::size_t>(f)];
            if (b > 0) CHECK(X(i, f) >= thr[static_cast<std::size_t>(b - 1)]);
            if (b < static_cast<int>(thr.size())) CHECK(X(i, f) < thr[static_cast<std::size_t>(b)]);
        }
    // quantile bins on a continuous feature are roughly equal-count
    std::vector<int> cnt(static_cast<std::size_t>(B.n_bins(0)), 0);
    for (int i = 0; i < 1000; ++i) ++cnt[B.bins[static_cast<std::size_t>(i)]];
    CHECK(*std::max_element(cnt.begin(), cnt.end()) <= 2 * 1000 / 32 + 2);
}

TEST_CASE("a pure-noise target yields no splits with min_child and gamma; validation") {
    qc::RngStream rng(54, 0, 10);
    Mat X(200, 2);
    Vec y(200, 3.0);  // constant target: zero gradient everywhere after the base score
    for (int i = 0; i < 200; ++i) X(i, 0) = X(i, 1) = rng.normal();
    GbtConfig cfg;
    cfg.n_trees = 5;
    Gbt g;
    g.fit(X, y, cfg);
    for (const auto& t : g.trees()) CHECK(t.size() == 1);
    const double row[2] = {0.1, 0.2};
    CHECK(qc::test::close(g.predict_row(row), 3.0, 1e-12));
    GbtConfig bad = cfg;
    bad.max_bins = 1;
    CHECK_THROWS_AS((void)g.fit(X, y, bad), std::invalid_argument);
    bad = cfg;
    bad.loss = GbtConfig::Loss::Logistic;
    CHECK_THROWS_AS((void)g.fit(X, y, bad), std::invalid_argument);   // labels must be 0/1
    X(0, 0) = std::nan("");
    CHECK_THROWS_AS((void)g.fit(X, y, cfg), std::invalid_argument);
}
