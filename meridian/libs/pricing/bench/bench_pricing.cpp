// Pricing micro-benchmarks. Writes name,unit,value,iters rows to --out (default mer_bench_pricing.csv).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <qc/cli.hpp>
#include <qc/csv.hpp>
#include <qc/timer.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/dual_math.hpp"
#include "meridian/pricing/lewis.hpp"

using namespace meridian::pricing;

namespace {
volatile double g_sink = 0.0;

// Median over 7 repetitions of the mean time per call, in microseconds.
template <class F>
double time_us(F&& f, int iters) {
    std::vector<double> reps;
    for (int rep = 0; rep < 7; ++rep) {
        qc::Stopwatch sw;
        sw.start();
        for (int i = 0; i < iters; ++i) g_sink = g_sink + f(i);
        reps.push_back(sw.elapsed_s() * 1e6 / iters);
    }
    std::sort(reps.begin(), reps.end());
    return reps[3];
}
}  // namespace

int main(int argc, char** argv) {
    const qc::Args args(argc, argv, {"out"});
    qc::CsvWriter csv(args.get_str("out", "mer_bench_pricing.csv"), {"name", "unit", "value", "iters"});
    auto row = [&](const char* name, double v, int iters) {
        std::printf("%-28s %10.3f us\n", name, v);
        csv.row({std::string(name), std::string("us"), v, static_cast<std::int64_t>(iters)});
    };
    const HestonParams fo{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
    const auto hes = heston_cf(0, 0, fo, 1.0);
    const auto vg = vg_cf(0.1, 0.0, 0.12, -0.14, 0.2, 0.1);
    std::vector<double> K64;
    for (int i = 0; i < 64; ++i) K64.push_back(70.0 + 60.0 * i / 63.0);
    const CosConfig c256{256, 12.0, true};

    row("cos_heston_n256_1strike", time_us([&](int i) { return cos_price(*hes, 100, 100 + 1e-9 * i, 0, 0, true, c256); }, 2000), 2000);
    row("cos_heston_n256_64strikes", time_us([&](int) { return cos_strip(*hes, 100, K64, 0, 0, true, c256)[7]; }, 200), 200);
    row("cos_vg_n256", time_us([&](int i) { return cos_price(*vg, 100, 90 + 1e-9 * i, 0.1, 0, true, {256, 12.0, true}); }, 2000), 2000);
    row("lewis_heston", time_us([&](int i) { return lewis_price(*hes, 100, 100 + 1e-9 * i, 0, 0, true); }, 100), 100);
    row("bs_price", time_us([&](int i) { return bs_price(100, 100 + 1e-9 * i, 1.0, 0.05, 0.0, 0.2, true); }, 200000), 200000);
    const double p0 = bs_price(100, 100, 1.0, 0.05, 0.0, 0.2, true);
    row("bs_implied_vol", time_us([&](int i) { return *implied_vol(p0 + 1e-9 * i, 100, 100, 1.0, 0.05, 0.0, true); }, 20000), 20000);

    // Dual<4> vs double: the same Black price, discounted, with 4 derivative lanes.
    const double td = time_us([&](int i) { return bs_price(100 + 1e-9 * i, 100, 1.0, 0.05, 0.0, 0.2, true); }, 200000);
    using D4 = Dual<4>;
    const double tdual = time_us([&](int i) {
        const D4 S = D4::variable(100.0 + 1e-9 * i, 0), sg = D4::variable(0.2, 1), T = D4::variable(1.0, 2), r = D4::variable(0.05, 3);
        const D4 F = S * exp(r * T), s = sg * sqrt(T);
        return (exp(-r * T) * bs_price<D4>(OptType::Call, F, 100.0, s)).v;
    }, 200000);
    row("bs_double_for_ratio", td, 200000);
    row("bs_dual4", tdual, 200000);
    const double ratio = tdual / td;
    std::printf("Dual<4> / double time ratio = %.2f (rv measured 2.0x [S])\n", ratio);
    csv.row({std::string("dual4_over_double"), std::string("ratio"), ratio, static_cast<std::int64_t>(200000)});
    return 0;
}
