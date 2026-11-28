// MLP training: sin(x), determinism, classification.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <cstring>

#include "meridian/ml/metrics.hpp"
#include "meridian/ml/mlp.hpp"

using namespace meridian::ml;

TEST_CASE("learns sin(x) on [-pi, pi] with MSE < 0.01 in 200 epochs") {
    constexpr int n = 400;
    qc::RngStream rng(81, 0, 10);
    Mat X(n, 1);
    Vec y(n);
    const double pi = std::acos(-1.0);
    for (int i = 0; i < n; ++i) {
        X(i, 0) = (2.0 * rng.uniform() - 1.0) * pi;
        y[static_cast<std::size_t>(i)] = std::sin(X(i, 0));
    }
    MlpConfig cfg;
    cfg.hidden = {16};
    cfg.lr = 0.01;
    cfg.epochs = 200;
    cfg.batch = 32;
    cfg.seed = 7;
    Mlp m;
    m.fit(X, y, cfg);
    Mat G(201, 1);
    Vec t(201);
    for (int i = 0; i <= 200; ++i) {
        G(i, 0) = -pi + 2.0 * pi * i / 200.0;
        t[static_cast<std::size_t>(i)] = std::sin(G(i, 0));
    }
    const Vec p = m.predict(G);
    double mse = 0;
    for (std::size_t i = 0; i < p.size(); ++i) mse += (p[i] - t[i]) * (p[i] - t[i]) / 201.0;
    CHECK(mse < 0.01);   // wide margin: typically about 1e-3 or less
    CHECK(m.loss(X, y) < 0.01);
}

TEST_CASE("fit is deterministic for a seed and depends on it") {
    qc::RngStream rng(82, 0, 10);
    Mat X(100, 2);
    Vec y(100);
    for (int i = 0; i < 100; ++i) {
        X(i, 0) = rng.normal();
        X(i, 1) = rng.normal();
        y[static_cast<std::size_t>(i)] = X(i, 0) - X(i, 1);
    }
    MlpConfig cfg;
    cfg.epochs = 5;
    Mlp a, b, c;
    a.fit(X, y, cfg);
    b.fit(X, y, cfg);
    cfg.seed = 99;
    c.fit(X, y, cfg);
    CHECK(std::memcmp(a.params().data(), b.params().data(), a.params().size() * sizeof(double)) == 0);
    CHECK(std::memcmp(a.params().data(), c.params().data(), a.params().size() * sizeof(double)) != 0);
}

TEST_CASE("logistic output separates a circle with relu units") {
    constexpr int n = 1200;
    qc::RngStream rng(83, 0, 10);
    Mat X(n, 2);
    Vec y(n);
    for (int i = 0; i < n; ++i) {
        X(i, 0) = 2 * rng.uniform() - 1;
        X(i, 1) = 2 * rng.uniform() - 1;
        y[static_cast<std::size_t>(i)] = X(i, 0) * X(i, 0) + X(i, 1) * X(i, 1) < 0.5 ? 1.0 : 0.0;
    }
    MlpConfig cfg;
    cfg.hidden = {16, 16};
    cfg.act = MlpConfig::Act::Relu;
    cfg.logistic_output = true;
    cfg.lr = 0.01;
    cfg.epochs = 80;
    cfg.batch = 32;
    Mlp m;
    m.fit(X, y, cfg);
    const Vec p = m.predict(X);
    CHECK(auc(p, y) > 0.97);
    CHECK(accuracy(p, y) > 0.9);
}
