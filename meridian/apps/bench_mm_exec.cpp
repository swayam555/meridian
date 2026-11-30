// mer_bench_apps [--quick] [--out FILE]: baselines for the two libraries without a bench of their own (mm, exec): one
// row per closed-form or solver call (TESTPLAN 9.3). Compared by tools/bench_all.sh against bench_mm_exec_baseline.csv.
#include <cstdio>
#include <cstring>
#include <string>

#include "meridian/core/bench.hpp"
#include "meridian/exec/almgren_chriss.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"
#include "meridian/mm/avellaneda_stoikov.hpp"
#include "meridian/mm/glft.hpp"

using namespace meridian;

int main(int argc, char** argv) {
    std::string out = "bench_mm_exec.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    core::bench_truncate_csv(out);
    const std::int64_t batches = quick ? 50 : 500;
    auto run = [&](const char* name, std::int64_t batch, auto&& op) {
        const auto s = core::bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) core::bench_keep(op(i));
            },
            batch, batches, 5);
        std::printf("%-20s p50=%10.1f ns  p99=%10.1f ns\n", name, s.ns_per_op_p50, s.ns_per_op_p99);
        core::bench_write_csv(out, name, s);
    };
    run("glft_closed_form", 4096, [](std::int64_t i) {
        const mm::GlftParams p{0.1, 0.5, 0.6, 0.18, 10};
        return mm::glft_closed_form(static_cast<double>(i % 21 - 10), p).bid_off;
    });
    exec::AcParams ac{10000, 600, 20, 0.05, 0.02, 0.0005, 1e-6, 0.0};
    run("ac_discrete_n20", 512, [&](std::int64_t i) {
        ac.lambda = 1e-6 * static_cast<double>(1 + i % 7);
        return exec::ac_discrete(ac).trades.front();
    });
    run("ow_optimal", 4096, [](std::int64_t i) { return exec::ow_optimal(1000.0 + static_cast<double>(i % 5), 600.0, 0.01).x0; });
    return 0;
}
