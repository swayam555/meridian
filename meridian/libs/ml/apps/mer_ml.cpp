// mer_ml cv  [--t=6000] [--horizon=20] [--k=5] [--embargo=0.01] [--trees=100] [--depth=3] [--seed=1] [--signal=0.15]
//        ffd [--d=0.5] [--threshold=1e-5] [--n=500] [--seed=1]
// `cv` trains logistic regression and a GBT on synthetic order-flow-imbalance features to predict the sign of the next
// `horizon`-bar mid-price move, scored by purged+embargoed K-fold and by plain K-fold (labels overlap, so plain CV is
// optimistic). The mid-price increments carry a small true dependence on lagged OFI (`signal`); the last two feature
// columns are pure noise. Data are synthetic: the numbers say nothing about real markets.
// `ffd` prints the fractional-differencing weights and the ADF-free memory check: correlation of the FFD series with
// the level series of a random walk.
#include <qc/cli.hpp>
#include <qc/parallel.hpp>
#include <qc/rng.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include <meridian/eval/cv.hpp>

#include "meridian/ml/features.hpp"
#include "meridian/ml/gbt.hpp"
#include "meridian/ml/logistic.hpp"
#include "meridian/ml/metrics.hpp"

using namespace meridian::ml;
namespace ev = meridian::eval;

namespace {

struct Data {
    Mat X;
    Vec y;
    std::vector<ev::Interval> iv;
};

Data synth(int T, int horizon, double signal, std::uint64_t seed) {
    qc::RngStream rng(seed, 0, 10);
    std::vector<double> ofi(static_cast<std::size_t>(T)), dp(static_cast<std::size_t>(T), 0.0);
    double o = 0;
    for (int t = 0; t < T; ++t) {
        o = 0.7 * o + rng.normal();
        ofi[static_cast<std::size_t>(t)] = o;
        dp[static_cast<std::size_t>(t)] = (t > 0 ? signal * ofi[static_cast<std::size_t>(t - 1)] : 0.0) + rng.normal();
    }
    const int n = T - horizon;
    Data d{Mat(n, 5), Vec(static_cast<std::size_t>(n)), {}};
    for (int i = 0; i < n; ++i) {
        double fut = 0;
        for (int j = 1; j <= horizon; ++j) fut += dp[static_cast<std::size_t>(i + j)];
        d.y[static_cast<std::size_t>(i)] = fut > 0 ? 1.0 : 0.0;
        d.iv.push_back({i, i + horizon});
        d.X(i, 0) = ofi[static_cast<std::size_t>(i)];
        d.X(i, 1) = i > 0 ? ofi[static_cast<std::size_t>(i - 1)] : 0.0;
        d.X(i, 2) = ofi[static_cast<std::size_t>(i)] * std::fabs(ofi[static_cast<std::size_t>(i)]);   // nonlinear OFI
        d.X(i, 3) = rng.normal();
        d.X(i, 4) = rng.normal();
    }
    return d;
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

int cmd_cv(const qc::Args& a) {
    const int T = static_cast<int>(a.get_int("t", 6000)), horizon = static_cast<int>(a.get_int("horizon", 20));
    const int k = static_cast<int>(a.get_int("k", 5));
    const double embargo = a.get_double("embargo", 0.01);
    const Data d = synth(T, horizon, a.get_double("signal", 0.15), a.get_u64("seed", 1));
    GbtConfig gc;
    gc.loss = GbtConfig::Loss::Logistic;
    gc.n_trees = static_cast<int>(a.get_int("trees", 100));
    gc.max_depth = static_cast<int>(a.get_int("depth", 3));
    gc.eta = 0.03;
    gc.min_child = 100;
    gc.threads = qc::default_threads() > 4 ? 4u : qc::default_threads();
    std::vector<ev::Interval> point;
    for (std::size_t i = 0; i < d.iv.size(); ++i) point.push_back({static_cast<std::int64_t>(i), static_cast<std::int64_t>(i)});
    std::printf("synthetic OFI data: %zu samples, horizon %d, %d-fold, embargo %.3g (mean AUC over folds)\n", d.iv.size(), horizon, k, embargo);
    std::printf("%-10s %14s %14s\n", "model", "purged+embargo", "plain K-fold");
    for (const bool use_gbt : {false, true}) {
        double auc_p = 0, auc_u = 0;
        for (const bool purge : {true, false}) {
            const auto splits = purge ? ev::purged_kfold(d.iv, k, embargo) : ev::purged_kfold(point, k, 0.0);
            double sum = 0;
            for (const auto& s : splits) {
                const Mat Xtr = rows(d.X, s.train), Xte = rows(d.X, s.test);
                const Vec ytr = pick(d.y, s.train), yte = pick(d.y, s.test);
                Vec score;
                if (use_gbt) {
                    Gbt g;
                    g.fit(Xtr, ytr, gc);
                    score = g.predict(Xte);
                } else {
                    score = logistic_irls(Xtr, ytr, 1.0).m.predict(Xte);
                }
                sum += auc(score, yte);
            }
            (purge ? auc_p : auc_u) = sum / static_cast<double>(splits.size());
        }
        std::printf("%-10s %14.4f %14.4f\n", use_gbt ? "gbt" : "logistic", auc_p, auc_u);
    }
    Gbt full;
    full.fit(d.X, d.y, gc);
    const auto gain = full.feature_gain();
    std::printf("GBT feature gain (ofi, ofi_lag1, ofi|ofi|, noise, noise):");
    for (const double g : gain) std::printf(" %.2f", g);
    std::printf("\n");
    return 0;
}

int cmd_ffd(const qc::Args& a) {
    const double d = a.get_double("d", 0.5), thr = a.get_double("threshold", 1e-5);
    const int n = static_cast<int>(a.get_int("n", 3000));
    const Vec w = ffd_weights(d, thr);
    std::printf("FFD d = %g, threshold %g: window %zu; first weights:", d, thr, w.size());
    for (std::size_t i = 0; i < w.size() && i < 8; ++i) std::printf(" %.7g", w[i]);
    std::printf("\n");
    qc::RngStream rng(a.get_u64("seed", 1), 0, 10);
    std::vector<double> x(static_cast<std::size_t>(n));
    double s = 0;
    for (double& v : x) v = (s += rng.normal());
    const Vec f = ffd_apply(x, w);
    if (f.size() < 3) { std::printf("series too short for this window\n"); return 0; }
    double mx = 0, mf = 0, sxx = 0, sff = 0, sxf = 0;
    const std::size_t off = w.size() - 1, m = f.size();
    for (std::size_t i = 0; i < m; ++i) { mx += x[off + i] / static_cast<double>(m); mf += f[i] / static_cast<double>(m); }
    for (std::size_t i = 0; i < m; ++i) {
        sxx += (x[off + i] - mx) * (x[off + i] - mx);
        sff += (f[i] - mf) * (f[i] - mf);
        sxf += (x[off + i] - mx) * (f[i] - mf);
    }
    std::printf("random walk of %d steps -> %zu FFD values; corr(level, FFD) = %.4f (d=0: 1, d=1: about 0)\n", n, m, sxf / std::sqrt(sxx * sff));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::invalid_argument("usage: mer_ml cv|ffd [--key=value ...]");
        const std::string cmd = argv[1];
        const qc::Args a(argc - 1, argv + 1, {"t", "horizon", "k", "embargo", "trees", "depth", "seed", "signal", "d", "threshold", "n"});
        if (cmd == "cv") return cmd_cv(a);
        if (cmd == "ffd") return cmd_ffd(a);
        throw std::invalid_argument("unknown command " + cmd + " (use cv or ffd)");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_ml: %s\n", e.what());
        return 2;
    }
}
