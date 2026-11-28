// mer_american: American put by PDE, CRR and Longstaff-Schwartz, or the 2-asset Bermudan max-call by LSM.
//   mer_american [--mode=put] --S=36 --K=40 --T=1 --r=0.06 --q=0 --sigma=0.2 --paths=100000 --dates=50 --threads=4
//   mer_american --mode=maxcall --S=100 --K=100 --T=3 --r=0.05 --q=0.1 --sigma=0.2 --corr=0 --dates=9
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>

#include <qc/cli.hpp>
#include <qc/parallel.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/lsm.hpp"
#include "meridian/pricing/pde.hpp"
#include "meridian/pricing/tree.hpp"

using namespace meridian::pricing;

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"mode", "S", "K", "T", "r", "q", "sigma", "corr", "paths", "dates", "seed", "threads",
                                      "nS", "nT", "tree-steps"});
        const std::string mode = a.get_str("mode", "put");
        const bool maxcall = mode == "maxcall";
        if (!maxcall && mode != "put") throw std::invalid_argument("--mode must be put or maxcall");
        const double S = a.get_double("S", maxcall ? 100 : 36), K = a.get_double("K", maxcall ? 100 : 40);
        const double T = a.get_double("T", maxcall ? 3 : 1), r = a.get_double("r", maxcall ? 0.05 : 0.06);
        const double q = a.get_double("q", maxcall ? 0.1 : 0.0), sigma = a.get_double("sigma", 0.2);
        const int dates = static_cast<int>(a.get_int("dates", maxcall ? 9 : std::max(1L, std::lround(50 * T))));
        LsmConfig cfg;
        cfg.paths = static_cast<int>(a.get_int("paths", 100000));
        cfg.steps = dates;
        cfg.seed = a.get_u64("seed", 1);
        cfg.threads = static_cast<unsigned>(a.get_int("threads", qc::default_threads()));
        if (maxcall) {
            const double S0[2] = {S, S}, corr = a.get_double("corr", 0.0);
            const auto m = lsm_bermudan_max_call(S0, K, T, r, q, sigma, corr, dates, cfg);
            std::printf("Bermudan max-call, 2 assets, S0=%g K=%g T=%g dates=%d\n", S, K, T, dates);
            std::printf("LSM (low-biased) = %.4f  se = %.4f\n", m.price, m.se);
            return 0;
        }
        const PdeConfig pde{static_cast<int>(a.get_int("nS", 800)), static_cast<int>(a.get_int("nT", 400)), 4.0, 2};
        const int tree_steps = static_cast<int>(a.get_int("tree-steps", 4000));
        std::printf("Put S=%g K=%g T=%g r=%g q=%g sigma=%g\n", S, K, T, r, q, sigma);
        std::printf("European  Black-Scholes = %.6f\n", bs_price(S, K, T, r, q, sigma, false));
        std::printf("European  PDE %dx%d     = %.6f\n", pde.nS, pde.nT, pde_price_1d(S, K, T, r, q, sigma, false, false, pde));
        std::printf("American  PDE %dx%d     = %.6f\n", pde.nS, pde.nT, pde_price_1d(S, K, T, r, q, sigma, false, true, pde));
        std::printf("American  CRR n=%d      = %.6f\n", tree_steps, crr_price(S, K, T, r, q, sigma, tree_steps, false, true));
        const auto m = lsm_american_put(S, K, T, r, q, sigma, cfg);
        std::printf("American  LSM %d dates     = %.4f  se = %.4f (low-biased)\n", dates, m.price, m.se);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
