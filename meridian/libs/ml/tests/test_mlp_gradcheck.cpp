// MLP analytic gradient vs central differences on three random networks.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>

#include "meridian/ml/mlp.hpp"

using namespace meridian::ml;

namespace {
void check_net(const MlpConfig& cfg, int n_in, std::uint64_t seed) {
    qc::RngStream rng(seed, 0, 10);
    const int n = 12;
    Mat X(n, n_in);
    Vec y(n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n_in; ++j) X(i, j) = rng.normal();
        y[static_cast<std::size_t>(i)] = cfg.logistic_output ? (rng.uniform() < 0.5 ? 1.0 : 0.0) : rng.normal();
    }
    Mlp m;
    m.init(n_in, cfg);
    for (double& v : m.params()) v += 0.1 * rng.normal();  // non-zero biases too
    const Vec g = m.gradient(X, y);
    REQUIRE(g.size() == m.params().size());
    const double h = 1e-6;
    int bad = 0;
    for (std::size_t k = 0; k < g.size(); ++k) {
        const double p0 = m.params()[k];
        m.params()[k] = p0 + h;
        const double lp = m.loss(X, y);
        m.params()[k] = p0 - h;
        const double lm = m.loss(X, y);
        m.params()[k] = p0;
        const double fd = (lp - lm) / (2 * h);
        // rel 1e-6 (the WORKPLAN number); the 1e-9 absolute floor is the central-difference rounding noise
        // (loss ~ 1, eps 1e-16, divided by 2h) for components whose true value is almost 0.
        if (std::fabs(g[k] - fd) > 1e-6 * std::fmax(std::fabs(g[k]), std::fabs(fd)) + 1e-9) ++bad;
    }
    CHECK(bad == 0);
}
}  // namespace

TEST_CASE("gradient check: tanh, one hidden layer, squared loss") {
    MlpConfig c;
    c.hidden = {5};
    check_net(c, 3, 71);
}

TEST_CASE("gradient check: tanh, two hidden layers, logistic output, l2") {
    MlpConfig c;
    c.hidden = {4, 3};
    c.logistic_output = true;
    c.l2 = 0.1;
    check_net(c, 4, 72);
}

TEST_CASE("gradient check: relu, two hidden layers, squared loss") {
    MlpConfig c;
    c.hidden = {6, 4};
    c.act = MlpConfig::Act::Relu;
    check_net(c, 2, 73);
}
