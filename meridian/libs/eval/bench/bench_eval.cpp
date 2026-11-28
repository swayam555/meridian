// mer_bench_eval [--quick] [--out=path]: dsr, pbo_cscv_16 (T = 1000, N = 50), purged_kfold (T = 1e5, k = 5).
// CSV columns (TESTPLAN 9.1): name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size. Default output bench/eval.csv.
#include <qc/csv.hpp>
#include <qc/rng.hpp>
#include <qc/timer.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "meridian/eval/cv.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"

using namespace meridian::eval;

namespace {
volatile double g_sink = 0;  // keeps the optimiser from deleting the work

struct Row {
    std::string name;
    double p50, p90, p99, mops;
    int batches, batch_size;
};

// Batch size is chosen so that one batch takes at least 100 us.
Row run(const std::string& name, const std::function<void()>& op, int batches) {
    for (int i = 0; i < 3; ++i) op();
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
    std::string out = "bench/eval.csv";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        else if (std::strncmp(argv[i], "--out=", 6) == 0) out = argv[i] + 6;
        else {
            std::fprintf(stderr, "usage: mer_bench_eval [--quick] [--out=path]\n");
            return 2;
        }
    }
    const int batches = quick ? 5 : 50;
    qc::RngStream rng(20250101, 0, 10);
    meridian::numerics::Mat perf(1000, 50);
    for (double& v : perf.a) v = rng.normal();
    std::vector<Interval> labels;
    for (std::int64_t i = 0; i < 100000; ++i) labels.push_back({i, i + 20});

    std::vector<Row> rows;
    double sr = 0.1;
    rows.push_back(run("dsr", [&] {
        sr = sr > 0.2 ? 0.1 : sr + 1e-6;  // vary the input so the call cannot be hoisted
        g_sink = dsr(sr, 1000, -0.2, 4.0, 1000, 0.001);
    }, batches));
    rows.push_back(run("pbo_cscv_16", [&] { g_sink = pbo_cscv(perf, 16).pbo; }, batches));
    rows.push_back(run("purged_kfold", [&] {
        g_sink = static_cast<double>(purged_kfold(labels, 5, 0.01).back().train.size());
    }, batches));

    qc::CsvWriter w(out, {"name", "ns_p50", "ns_p90", "ns_p99", "mops", "batches", "batch_size"});
    for (const Row& r : rows) {
        w.row({r.name, r.p50, r.p90, r.p99, r.mops, static_cast<std::int64_t>(r.batches), static_cast<std::int64_t>(r.batch_size)});
        std::printf("%-14s p50 %12.0f ns  p90 %12.0f  p99 %12.0f  %10.5f Mops/s  (%d batches of %d)\n", r.name.c_str(),
                    r.p50, r.p90, r.p99, r.mops, r.batches, r.batch_size);
    }
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
