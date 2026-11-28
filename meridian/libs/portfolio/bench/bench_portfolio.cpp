// mer_bench_portfolio [--quick] [--out=path]: one row per solver call. CSV columns as TESTPLAN 9.1.
#include <qc/csv.hpp>
#include <qc/rng.hpp>
#include <qc/timer.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "meridian/portfolio/hrp.hpp"
#include "meridian/portfolio/kelly.hpp"
#include "meridian/portfolio/markowitz.hpp"
#include "meridian/portfolio/risk_parity.hpp"

using namespace meridian::portfolio;
namespace {
volatile double g_sink = 0.0;
struct Row {
    std::string name;
    double p50, p90, p99, mops;
    int batches, batch_size;
};
Row run(const std::string& name, const std::function<void()>& op, int batches) {
    op();
    int b = 1;
    for (;;) {
        const std::uint64_t t0 = qc::now_ns();
        for (int i = 0; i < b; ++i) op();
        if (qc::now_ns() - t0 >= 100000 || b >= (1 << 20)) break;
        b *= 2;
    }
    std::vector<double> per;
    for (int k = 0; k < batches; ++k) {
        const std::uint64_t t0 = qc::now_ns();
        for (int i = 0; i < b; ++i) op();
        per.push_back(static_cast<double>(qc::now_ns() - t0) / b);
    }
    std::sort(per.begin(), per.end());
    const auto at = [&](double q) { return per[static_cast<std::size_t>(q * static_cast<double>(per.size() - 1) + 0.5)]; };
    return {name, at(0.5), at(0.9), at(0.99), 1e3 / at(0.5), batches, b};
}
}  // namespace

int main(int argc, char** argv) {
    bool quick = false;
    std::string out = "bench/portfolio.csv";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        else if (std::strncmp(argv[i], "--out=", 6) == 0) out = argv[i] + 6;
        else {
            std::fprintf(stderr, "usage: mer_bench_portfolio [--quick] [--out=path]\n");
            return 2;
        }
    }
    const int batches = quick ? 5 : 20, n = 20;
    qc::RngStream rng(20250102, 0, 12);
    meridian::numerics::Mat A(n, 2 * n), S(n, n);
    for (double& v : A.a) v = rng.normal();
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            double s = 0;
            for (int k = 0; k < 2 * n; ++k) s += A(i, k) * A(j, k);
            S(i, j) = s / (2 * n) * 0.04;
        }
    meridian::numerics::Vec mu(n);
    for (double& v : mu) v = 0.02 + 0.1 * rng.uniform();
    Constraints lo;
    lo.long_only = true;
    std::vector<Row> rows;
    rows.push_back(run("min_var_closed_n20", [&] { g_sink = g_sink + min_variance_closed_form(S)[0]; }, batches));
    rows.push_back(run("min_var_qp_n20", [&] { g_sink = g_sink + min_variance(S, lo).w[0]; }, batches));
    rows.push_back(run("max_sharpe_n20", [&] { g_sink = g_sink + max_sharpe(mu, S, 0.01, lo).w[0]; }, batches));
    rows.push_back(run("erc_n20", [&] { g_sink = g_sink + erc(S)[0]; }, batches));
    rows.push_back(run("hrp_n20", [&] { g_sink = g_sink + hrp(S)[0]; }, batches));
    rows.push_back(run("kelly_binary", [&] { g_sink = g_sink + kelly_binary(0.6, 1.0); }, batches));
    qc::CsvWriter csv(out, {"name", "ns_p50", "ns_p90", "ns_p99", "mops", "batches", "batch_size"});
    for (const Row& r : rows) {
        std::printf("%-20s p50 %12.0f ns  p90 %12.0f  p99 %12.0f  (%d x %d)\n", r.name.c_str(), r.p50, r.p90, r.p99, r.batches, r.batch_size);
        csv.row({r.name, r.p50, r.p90, r.p99, r.mops, static_cast<std::int64_t>(r.batches), static_cast<std::int64_t>(r.batch_size)});
    }
    return 0;
}
