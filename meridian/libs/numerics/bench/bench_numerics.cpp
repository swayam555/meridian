// mer_bench_numerics [--quick] [--out=path]: admm_n50_m60, active_set_n20, jacobi_50, chol_200.
// CSV columns (TESTPLAN 9.1): name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size. Default output bench/numerics.csv
// relative to the working directory (ctest runs in build/<preset>).
#include <qc/csv.hpp>
#include <qc/rng.hpp>
#include <qc/timer.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "meridian/numerics/eigen.hpp"
#include "meridian/numerics/linalg.hpp"
#include "meridian/numerics/qp.hpp"

using namespace meridian::numerics;

namespace {
volatile double g_sink = 0;  // keeps the optimiser from deleting the work

struct Row {
    std::string name;
    double p50, p90, p99, mops;
    int batches, batch_size;
};

// Batch size is chosen so that one batch takes at least 100 us (about 70x the 1.4 us timer floor).
Row run(const std::string& name, const std::function<void()>& op, int batches) {
    for (int i = 0; i < 3; ++i) op();  // warm-up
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

Mat random_spd(qc::RngStream& rng, int n) {
    Mat m(n, n);
    for (double& v : m.a) v = rng.normal();
    Mat a = matmul(m, transpose(m));
    for (int i = 0; i < n; ++i) a(i, i) += 0.1 * n;
    return a;
}
}  // namespace

int main(int argc, char** argv) {
    bool quick = false;
    std::string out = "bench/numerics.csv";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        else if (std::strncmp(argv[i], "--out=", 6) == 0) out = argv[i] + 6;
        else {
            std::fprintf(stderr, "usage: mer_bench_numerics [--quick] [--out=path]\n");
            return 2;
        }
    }
    const int batches = quick ? 5 : 50;
    qc::RngStream rng(20250101, 0, 12);
    constexpr double kInf = std::numeric_limits<double>::infinity();

    // ADMM n = 50, m = 60: strictly convex, one-sided constraints active at a known point
    QpProblem admm;
    {
        const int n = 50, m = 60;
        admm.P = random_spd(rng, n);
        admm.A = Mat(m, n);
        for (double& v : admm.A.a) v = rng.normal();
        admm.q.resize(n);
        Vec x0(n);
        for (int i = 0; i < n; ++i) {
            admm.q[static_cast<std::size_t>(i)] = rng.normal();
            x0[static_cast<std::size_t>(i)] = rng.normal();
        }
        const Vec ax = matvec(admm.A, x0);
        admm.l.resize(m);
        admm.u.assign(m, kInf);
        for (int i = 0; i < m; ++i) admm.l[static_cast<std::size_t>(i)] = ax[static_cast<std::size_t>(i)] - rng.exponential();
    }
    // active set n = 20 with 25 inequalities and 3 equalities
    const int n20 = 20;
    const Mat G20 = random_spd(rng, n20);
    Vec g20(n20), x20(n20);
    for (int i = 0; i < n20; ++i) {
        g20[static_cast<std::size_t>(i)] = rng.normal();
        x20[static_cast<std::size_t>(i)] = rng.normal();
    }
    Mat CE(3, n20), CI(25, n20);
    for (double& v : CE.a) v = rng.normal();
    for (double& v : CI.a) v = rng.normal();
    Vec ce = matvec(CE, x20), ci = matvec(CI, x20);
    for (double& v : ci) v -= rng.exponential();
    const Mat J50 = [&] {
        Mat a(50, 50);
        for (int i = 0; i < 50; ++i) {
            for (int j = 0; j <= i; ++j) a(i, j) = a(j, i) = rng.normal();
        }
        return a;
    }();
    const Mat C200 = random_spd(rng, 200);

    std::vector<Row> rows;
    rows.push_back(run("admm_n50_m60", [&] { g_sink = qp_admm(admm).obj; }, batches));
    rows.push_back(run("active_set_n20", [&] { g_sink = qp_active_set(G20, g20, CE, ce, CI, ci).obj; }, batches));
    rows.push_back(run("jacobi_50", [&] { g_sink = sym_eigen(J50).values[0]; }, batches));
    rows.push_back(run("chol_200", [&] { g_sink = (*cholesky(C200))(199, 199); }, batches));

    qc::CsvWriter w(out, {"name", "ns_p50", "ns_p90", "ns_p99", "mops", "batches", "batch_size"});
    for (const Row& r : rows) {
        w.row({r.name, r.p50, r.p90, r.p99, r.mops, static_cast<std::int64_t>(r.batches), static_cast<std::int64_t>(r.batch_size)});
        std::printf("%-16s p50 %12.0f ns  p90 %12.0f  p99 %12.0f  %9.5f Mops/s  (%d batches of %d)\n", r.name.c_str(), r.p50,
                    r.p90, r.p99, r.mops, r.batches, r.batch_size);
    }
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
