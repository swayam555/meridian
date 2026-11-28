// mer_bench_alpha [--quick] [--out FILE]: adf_1000 (one ADF with AIC lag selection on 1000 points), kalman_step (one
// update of the 2-state hedge filter), johansen_4 (4 variables, T = 500, one lagged difference), ou_fit_1e4.
// Targets (ARCHITECTURE 8, soft): adf_1000 <= 1 ms, kalman_step <= 50 ns. Rows go to FILE (default bench_alpha.csv).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "meridian/alpha/adf.hpp"
#include "meridian/alpha/cointegration.hpp"
#include "meridian/alpha/kalman.hpp"
#include "meridian/alpha/ou.hpp"
#include "meridian/core/bench.hpp"
#include "meridian/core/rng_purpose.hpp"

using namespace meridian;

namespace {
void report(const std::string& out, const char* name, const core::BenchStats& s) {
    std::printf("%-12s p50=%10.1f ns  p90=%10.1f  p99=%10.1f  %9.4f Mops/s\n", name, s.ns_per_op_p50, s.ns_per_op_p90,
                s.ns_per_op_p99, s.mops);
    core::bench_write_csv(out, name, s);
}
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_alpha.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);
    auto rng = core::make_stream(1, 0, core::RngPurpose::TestData);
    std::vector<double> rw(1000);
    double w = 0.0;
    for (double& v : rw) v = (w += rng.normal());
    report(out, "adf_1000", core::bench_batched([&](std::int64_t b) {
               for (std::int64_t i = 0; i < b; ++i) core::bench_keep(alpha::adf(rw, alpha::Trend::Const).stat);
           }, 1, quick ? 20 : 200, 3));

    alpha::KalmanHedge kf(1e-4, 1.0, 1.0);
    std::vector<double> xs(4096), ys(4096);
    for (std::size_t i = 0; i < xs.size(); ++i) xs[i] = rng.normal(), ys[i] = 1.5 * xs[i] + 0.3 * rng.normal();
    report(out, "kalman_step", core::bench_batched([&](std::int64_t b) {
               for (std::int64_t i = 0; i < b; ++i) kf.update(ys[static_cast<std::size_t>(i) & 4095], xs[static_cast<std::size_t>(i) & 4095]);
               core::bench_keep(kf.beta());
           }, 4096, quick ? 50 : 500, 10));

    numerics::Mat Y(500, 4);
    double a[4] = {0, 0, 0, 0};
    for (int t = 0; t < 500; ++t)
        for (int j = 0; j < 4; ++j) Y(t, j) = (a[j] += rng.normal());
    report(out, "johansen_4", core::bench_batched([&](std::int64_t b) {
               for (std::int64_t i = 0; i < b; ++i) core::bench_keep(alpha::johansen(Y, 1, alpha::Trend::Const).trace[0]);
           }, 1, quick ? 20 : 200, 3));

    const auto ou = alpha::ou_simulate(5.0, 0.0, 0.3, 1.0 / 252, 10000, rng);
    report(out, "ou_fit_1e4", core::bench_batched([&](std::int64_t b) {
               for (std::int64_t i = 0; i < b; ++i) core::bench_keep(alpha::ou_fit(ou, 1.0 / 252).theta);
           }, 1, quick ? 50 : 500, 5));
    return 0;
}
