// mer_bench_ml [--quick] [--out=path]: gbt_hist_1e5x20 (one histogram pass over 1e5 rows x 20 features),
// gbt_predict_200x4 (one row through 200 depth-4 trees), logistic_fit (IRLS, 1e4 x 10).
// CSV columns (TESTPLAN 9.1): name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size. Default output bench/ml.csv.
#include <qc/csv.hpp>
#include <qc/rng.hpp>
#include <qc/timer.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "meridian/ml/gbt.hpp"
#include "meridian/ml/logistic.hpp"

using namespace meridian::ml;

namespace {
volatile double g_sink = 0;

struct Row {
    std::string name;
    double p50, p90, p99, mops;
    int batches, batch_size;
};

Row run(const std::string& name, const std::function<void()>& op, int batches) {
    for (int i = 0; i < 2; ++i) op();
    int b = 1;
    for (;;) {
        const std::uint64_t t0 = qc::now_ns();
        for (int i = 0; i < b; ++i) op();
        if (qc::now_ns() - t0 >= 100000 || b >= (1 << 20)) break;
        b *= 2;
    }
    std::vector<double> per_op;
    for (int k = 0; k < batches; ++k) {
        const std::uint64_t t0 = qc::now_ns();
        for (int i = 0; i < b; ++i) op();
        per_op.push_back(static_cast<double>(qc::now_ns() - t0) / b);
    }
    std::sort(per_op.begin(), per_op.end());
    const auto at = [&](double q) { return per_op[static_cast<std::size_t>(q * static_cast<double>(per_op.size() - 1) + 0.5)]; };
    return {name, at(0.5), at(0.9), at(0.99), 1e3 / at(0.5), batches, b};
}
}  // namespace

int main(int argc, char** argv) {
    bool quick = false;
    std::string out = "bench/ml.csv";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        else if (std::strncmp(argv[i], "--out=", 6) == 0) out = argv[i] + 6;
        else {
            std::fprintf(stderr, "usage: mer_bench_ml [--quick] [--out=path]\n");
            return 2;
        }
    }
    const int batches = quick ? 5 : 30;
    qc::RngStream rng(20250101, 0, 10);

    constexpr int n = 100000, p = 20;
    Mat X(n, p);
    Vec y(n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < p; ++j) X(i, j) = rng.normal();
        y[static_cast<std::size_t>(i)] = X(i, 0) * X(i, 1) + X(i, 2) + 0.5 * rng.normal();
    }
    const detail::Binned B = detail::make_bins(X, 64);
    std::vector<int> rows(n);
    for (int i = 0; i < n; ++i) rows[static_cast<std::size_t>(i)] = i;
    Vec g(n), h(n, 1.0);
    for (int i = 0; i < n; ++i) g[static_cast<std::size_t>(i)] = -y[static_cast<std::size_t>(i)];
    std::vector<detail::HistBin> hist;

    GbtConfig cfg;
    cfg.n_trees = 200;
    cfg.max_depth = 4;
    cfg.eta = 0.1;
    Mat Xs(5000, p);
    Vec ys(5000);
    for (int i = 0; i < 5000; ++i) {
        for (int j = 0; j < p; ++j) Xs(i, j) = X(i, j);
        ys[static_cast<std::size_t>(i)] = y[static_cast<std::size_t>(i)];
    }
    cfg.min_child = 5;
    Gbt model;
    model.fit(Xs, ys, cfg);
    std::printf("predict model: %d trees, depth 4\n", model.n_trees());

    Mat Xl(10000, 10);
    Vec yl(10000);
    for (int i = 0; i < 10000; ++i) {
        double z = 0.2;
        for (int j = 0; j < 10; ++j) {
            Xl(i, j) = rng.normal();
            z += 0.3 * Xl(i, j);
        }
        yl[static_cast<std::size_t>(i)] = rng.uniform() < 1.0 / (1.0 + std::exp(-z)) ? 1.0 : 0.0;
    }

    std::vector<Row> rws;
    rws.push_back(run("gbt_hist_1e5x20", [&] {
        detail::build_hist(B, rows, g, h, hist, 1);
        g_sink = hist[0].g;
    }, batches));
    std::size_t r = 0;
    rws.push_back(run("gbt_predict_200x4", [&] {
        r = (r + 1) % 5000;
        g_sink = model.predict_row(std::span<const double>(Xs.a.data() + r * p, p));
    }, batches));
    rws.push_back(run("logistic_fit", [&] { g_sink = logistic_irls(Xl, yl).m.b; }, batches));

    qc::CsvWriter w(out, {"name", "ns_p50", "ns_p90", "ns_p99", "mops", "batches", "batch_size"});
    for (const Row& rr : rws) {
        w.row({rr.name, rr.p50, rr.p90, rr.p99, rr.mops, static_cast<std::int64_t>(rr.batches), static_cast<std::int64_t>(rr.batch_size)});
        std::printf("%-18s p50 %12.0f ns  p90 %12.0f  p99 %12.0f  %10.5f Mops/s  (%d batches of %d)\n", rr.name.c_str(), rr.p50,
                    rr.p90, rr.p99, rr.mops, rr.batches, rr.batch_size);
    }
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
