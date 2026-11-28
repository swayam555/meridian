// mer_bench_risk [--quick] [--out=path]: garch_fit_2500, var_hist_250, evt_pot_fit.
// CSV columns (TESTPLAN 9.1): name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size. Default output bench/risk.csv.
#include <qc/csv.hpp>
#include <qc/rng.hpp>
#include <qc/timer.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "meridian/risk/evt.hpp"
#include "meridian/risk/garch.hpp"
#include "meridian/risk/var.hpp"

using namespace meridian::risk;

namespace {
volatile double g_sink = 0.0;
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
    std::string out = "bench/risk.csv";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        else if (std::strncmp(argv[i], "--out=", 6) == 0) out = argv[i] + 6;
        else {
            std::fprintf(stderr, "usage: mer_bench_risk [--quick] [--out=path]\n");
            return 2;
        }
    }
    const int batches = quick ? 5 : 30;
    const auto r2500 = garch_simulate({1e-6, 0.08, 0.90, 0, 0, true}, 2500, 1);
    qc::RngStream rng(20250101, 0, 12);
    std::vector<double> pnl(250), heavy(100000);
    for (double& x : pnl) x = rng.normal();
    for (double& x : heavy) {  // Student-t(4) losses: normal / sqrt(chi2_4 / 4)
        double c = 0.0;
        for (int k = 0; k < 4; ++k) {
            const double z = rng.normal();
            c += z * z;
        }
        x = rng.normal() / std::sqrt(c / 4.0);
    }
    std::vector<Row> rows;
    rows.push_back(run("garch_fit_2500", [&] { g_sink = g_sink + garch_fit(r2500).alpha; }, batches));
    rows.push_back(run("var_hist_250", [&] { g_sink = g_sink + historical(pnl, 0.99).var; }, batches));
    rows.push_back(run("evt_pot_fit", [&] { g_sink = g_sink + pot_fit(heavy, 0.95).xi; }, batches));
    qc::CsvWriter csv(out, {"name", "ns_p50", "ns_p90", "ns_p99", "mops", "batches", "batch_size"});
    for (const Row& r : rows) {
        std::printf("%-16s p50 %12.0f ns  p90 %12.0f  p99 %12.0f  (%d x %d)\n", r.name.c_str(), r.p50, r.p90, r.p99, r.batches, r.batch_size);
        csv.row({r.name, r.p50, r.p90, r.p99, r.mops, static_cast<std::int64_t>(r.batches), static_cast<std::int64_t>(r.batch_size)});
    }
    return 0;
}
