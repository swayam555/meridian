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
#include "meridian/pricing/calibrate.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/dual_math.hpp"
#include "meridian/pricing/lewis.hpp"
#include "meridian/pricing/lsm.hpp"
#include "meridian/pricing/pde.hpp"
#include "meridian/pricing/rough_heston.hpp"
#include "meridian/pricing/sabr.hpp"
#include "meridian/pricing/ssvi.hpp"
#include "meridian/pricing/svi.hpp"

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

    // Smile fitting (WP-15): noise-free slices, one fit per call.
    {
        const SviRaw truth{0.02, 0.3, -0.4, 0.05, 0.2};
        std::vector<double> k, w;
        for (int i = 0; i < 25; ++i) {
            k.push_back(-0.8 + 1.6 * i / 24.0);
            w.push_back(svi_w(truth, k.back()));
        }
        row("svi_fit_25pts", time_us([&](int i) { return svi_fit(k, w, 1 + i).rmse; }, 5), 5);
        const SsviParams sp{-0.3, 1.0, 0.5};
        std::vector<SsviQuote> q;
        for (double th : {0.02, 0.05, 0.1, 0.2, 0.4}) {
            for (int i = 0; i < 8; ++i) q.push_back({th, -0.6 + 1.0 * i / 7.0, ssvi_w(sp, th, -0.6 + 1.0 * i / 7.0)});
        }
        row("ssvi_fit_40pts", time_us([&](int) { return ssvi_calibrate(q).rmse; }, 50), 50);
        std::vector<double> sk, siv;
        for (double m : {0.7, 0.8, 0.9, 0.95, 1.0, 1.05, 1.1, 1.2, 1.35}) {
            sk.push_back(m);
            siv.push_back(sabr_iv_hagan(1.0, m, 1.0, 0.25, 0.5, -0.35, 0.6));
        }
        row("sabr_calibrate_9pts", time_us([&](int) { return sabr_calibrate(1.0, 1.0, 0.5, sk, siv).rmse; }, 200), 200);
        std::vector<HestonQuote> hq;
        for (double T : {0.25, 0.5, 1.0, 1.5, 2.0}) {
            const auto cf = heston_cf(0, 0, fo, T);
            for (double m : {0.8, 0.88, 0.94, 0.98, 1.02, 1.06, 1.12, 1.2}) {
                hq.push_back({T, 100 * m, cos_price(*cf, 100, 100 * m, 0, 0, m >= 1.0, c256), m >= 1.0});
            }
        }
        const HestonParams start{2.0, 0.05, 0.3, -0.3, 0.03};
        row("heston_calibrate_5x8", time_us([&](int) { return heston_calibrate(100, 0, 0, hq, start).rmse; }, 10), 10);
    }

    // WP-19: PDE, LSM (single thread, 1e5 regression + 1e5 pricing paths, 50 dates), rough Heston COS.
    row("pde_cn_400x400", time_us([&](int i) { return pde_price_1d(100, 100 + 1e-9 * i, 1.0, 0.05, 0.0, 0.2, false, false, {400, 400, 4.0, 2}); }, 5), 5);
    row("pde_american_400x400", time_us([&](int i) { return pde_price_1d(100, 100 + 1e-9 * i, 1.0, 0.05, 0.0, 0.2, false, true, {400, 400, 4.0, 2}); }, 5), 5);
    row("lsm_1e5", time_us([&](int) { return lsm_american_put(36, 40, 1.0, 0.06, 0.0, 0.2).price; }, 1), 1);
    {
        const RoughHestonParams rp{0.62, 0.1, 0.3156, 0.331, -0.681, 0.0392};
        row("rough_heston_cos_n256_s200", time_us([&](int i) { return cos_price(*rough_heston_cf(0, 0, rp, 1.0, 200), 100, 100 + 1e-9 * i, 0, 0, true, c256); }, 3), 3);
    }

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
