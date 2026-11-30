// Act 9, second part (DEMO H9, pricing-III): American put by PDE, binomial tree and Longstaff-Schwartz, the Bermudan
// max-call against the Andersen-Broadie intervals, and rough Heston at alpha = 1 against classical Heston.
#include <cmath>
#include <cstdio>

#include <qc/csv.hpp>

#include "demo_acts.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/lsm.hpp"
#include "meridian/pricing/pde.hpp"
#include "meridian/pricing/rough_heston.hpp"
#include "meridian/pricing/tree.hpp"

namespace meridian::demo {
using namespace meridian::pricing;

namespace {
struct Put {
    double S, sigma, T, ref;
};
// Finite-difference American values, K = 40, r = 0.06, q = 0 (research/02 section 4.1, as in test_lsm_slow).
constexpr Put kPuts[] = {
    {36, 0.2, 1, 4.487}, {36, 0.2, 2, 4.848}, {36, 0.4, 1, 7.109}, {36, 0.4, 2, 8.514}, {38, 0.2, 1, 3.257},
    {38, 0.2, 2, 3.751}, {38, 0.4, 1, 6.155}, {38, 0.4, 2, 7.675}, {40, 0.2, 1, 2.320}, {40, 0.2, 2, 2.890},
    {40, 0.4, 1, 5.318}, {40, 0.4, 2, 6.923}, {42, 0.2, 1, 1.621}, {42, 0.2, 2, 2.217}, {42, 0.4, 1, 4.588},
    {42, 0.4, 2, 6.250}, {44, 0.2, 1, 1.113}, {44, 0.2, 2, 1.693}, {44, 0.4, 1, 3.953}, {44, 0.4, 2, 5.647}};
struct Berm {
    double S0, ref, lo, hi;  // Andersen-Broadie 95% intervals (research/02 section 4.2)
};
constexpr Berm kBerm[] = {{90, 8.075, 8.053, 8.082}, {100, 13.902, 13.892, 13.934}, {110, 21.345, 21.316, 21.359}};
}  // namespace

ActResult act_american(const Ctx& c) {
    banner("act 9b: American, Bermudan, rough Heston");
    ActResult out;
    core::StateHasher h;
    qc::CsvWriter csv(out_path(c, "h9_american.csv"), {"item", "S", "sigma", "T", "got", "se", "reference", "diff"});
    auto row = [&](const char* item, double S, double sigma, double T, double got, double se, double ref) {
        csv.row({std::string(item), S, sigma, T, got, se, ref, got - ref});
        h.f64(got), h.f64(se);
    };
    const PdeConfig grid{800, 400, 4.0, 2};
    const double pde = pde_price_1d(100, 100, 1.0, 0.05, 0.0, 0.2, false, true, grid);
    const double crr = crr_price(100, 100, 1.0, 0.05, 0.0, 0.2, 8000, false, true);
    std::printf("American put S=K=100 sigma 0.2 r 0.05 T 1: PDE 800x400 %.5f, CRR n=8000 %.5f, difference %+.2e\n", pde, crr,
                pde - crr);
    row("pde_vs_crr8000", 100, 0.2, 1.0, pde, 0.0, crr);
    out.ok = std::fabs(pde - 6.090) <= 2e-3;

    const int paths = static_cast<int>(c.size(100'000, 10'000, 4096));
    int hard = 0, within2se = 0, below = 0;
    double worst = 0.0;
    for (const Put& p : kPuts) {
        const LsmConfig cfg{paths, static_cast<int>(50 * p.T), 3, true, 1, c.threads, true};
        const McPrice m = lsm_american_put(p.S, 40, p.T, 0.06, 0.0, p.sigma, cfg);
        hard += std::fabs(m.price - p.ref) <= 3.0 * m.se + 0.02;
        within2se += std::fabs(m.price - p.ref) <= 2.0 * m.se;
        below += m.price < p.ref;
        if (std::fabs(m.price - p.ref) > std::fabs(worst)) worst = m.price - p.ref;
        row("lsm_put", p.S, p.sigma, p.T, m.price, m.se, p.ref);
    }
    std::printf("LSM American put grid (%d + %d paths, 50 dates/yr): %d/20 within 3 se + 0.02, %d/20 within 2 se, %d/20 below "
                "the reference, worst difference %+.4f\n", paths, paths, hard, within2se, below, worst);
    const int bpaths = static_cast<int>(c.size(200'000, 20'000, 4096));
    int in_hard = 0, in_ab = 0;
    for (const Berm& b : kBerm) {
        const double S0[2] = {b.S0, b.S0};
        const LsmConfig cfg{bpaths, 9, 3, true, 1, c.threads, true};
        const McPrice m = lsm_bermudan_max_call(S0, 100, 3.0, 0.05, 0.1, 0.2, 0.0, 9, cfg);
        in_hard += m.price >= b.lo - 3 * m.se - 0.03 && m.price <= b.hi + 3 * m.se;
        in_ab += m.price >= b.lo && m.price <= b.hi;
        std::printf("Bermudan max-call S0=%g: LSM %.4f se %.4f, reference %.3f, Andersen-Broadie [%.3f, %.3f]%s\n", b.S0, m.price,
                    m.se, b.ref, b.lo, b.hi, m.price < b.lo ? " (below: low-biased)" : "");
        row("lsm_bermudan_max_call", b.S0, 0.2, 3.0, m.price, m.se, b.ref);
    }
    const int steps = static_cast<int>(c.size(2000, 400, 200));
    const RoughHestonParams as_rough{1.0, 1.5768, 0.0398, 0.5751, -0.5711, 0.0175};
    const auto cf = rough_heston_cf(0.0, 0.0, as_rough, 1.0, steps);
    const double rough = cos_price(*cf, 100, 100, 0, 0, true, {256, 12.0, true});
    std::printf("rough Heston alpha=1, %d Adams steps: %.9f vs Heston 5.785155434, |difference| %.2e\n", steps, rough,
                std::fabs(rough - 5.785155434));
    row("rough_heston_alpha1", 100, 0.0, 1.0, rough, 0.0, 5.785155434);
    std::printf("inside the hard bands: LSM %d/20, Bermudan %d/3 (inside the AB interval itself %d/3)\n", hard, in_hard, in_ab);
    if (!c.mini && !c.quick) out.ok &= hard == 20 && in_hard == 3 && std::fabs(rough - 5.785155434) <= 1e-6;
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
