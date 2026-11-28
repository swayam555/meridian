// mer_surface: Heston (COS) -> implied vols -> per-maturity SVI fit -> SSVI fit -> arbitrage checks -> Dupire local vol.
#include <cmath>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <vector>

#include <qc/cli.hpp>
#include <qc/csv.hpp>

#include "meridian/pricing/arbitrage.hpp"
#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/local_vol.hpp"
#include "meridian/pricing/ssvi.hpp"

using namespace meridian::pricing;

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"nmat", "nstrikes", "kmax", "out", "kappa", "theta", "volvol", "rho", "v0", "seed"});
        const HestonParams hp{a.get_double("kappa", 1.5768), a.get_double("theta", 0.0398), a.get_double("volvol", 0.5751),
                              a.get_double("rho", -0.5711), a.get_double("v0", 0.0175)};
        const int nmat = static_cast<int>(a.get_int("nmat", 5)), nk = static_cast<int>(a.get_int("nstrikes", 15));
        const double kmax = a.get_double("kmax", 0.4);
        const std::uint64_t seed = a.get_u64("seed", 1);
        if (nmat < 2 || nk < 7 || !(kmax > 0.0)) throw std::invalid_argument("need --nmat >= 2, --nstrikes >= 7, --kmax > 0");
        const double S = 100.0;
        qc::CsvWriter csv(a.get_str("out", "mer_surface.csv"), {"T", "k", "iv_heston", "iv_svi", "w_svi", "local_vol"});

        std::vector<double> Ts;
        std::vector<SviRaw> slices;
        std::vector<SsviQuote> ssvi_q;
        std::printf("Heston kappa=%g theta=%g sigma=%g rho=%g v0=%g, S=%g r=q=0\n", hp.kappa, hp.theta, hp.sigma, hp.rho, hp.v0, S);
        std::printf("%-6s %-10s %-10s %-10s %-10s %-10s\n", "T", "svi_rmse(w)", "ATM_w", "min_g", "iv_err_max", "n");
        std::vector<std::vector<double>> ks(nmat), ivs(nmat);
        for (int j = 0; j < nmat; ++j) {
            const double T = 0.25 * (j + 1);
            const auto cf = heston_cf(0.0, 0.0, hp, T);
            std::vector<double> k(nk), w(nk), K(nk);
            const double kk = kmax * std::sqrt(T);
            for (int i = 0; i < nk; ++i) {
                k[i] = -kk + 2.0 * kk * i / (nk - 1);
                K[i] = S * std::exp(k[i]);
            }
            const auto pc = cos_strip(*cf, S, K, 0.0, 0.0, true, CosConfig{512, 12.0, true});
            for (int i = 0; i < nk; ++i) {
                const auto iv = implied_vol(pc[i], S, K[i], T, 0.0, 0.0, true);
                if (!iv) throw std::runtime_error("implied vol failed");
                w[i] = *iv * *iv * T;
                ivs[j].push_back(*iv);
            }
            const SviFit fit = svi_fit(k, w, seed + j);
            Ts.push_back(T);
            slices.push_back(fit.params);
            ks[j] = k;
            const auto rep = check_svi_slice(fit.params, -1.5, 1.5, 601);
            double ive = 0;
            for (int i = 0; i < nk; ++i) ive = std::max(ive, std::fabs(std::sqrt(svi_w(fit.params, k[i]) / T) - ivs[j][i]));
            std::printf("%-6.2f %-10.2e %-10.5f %-10.4f %-10.2e %-10d\n", T, fit.rmse, svi_w(fit.params, 0.0), rep.min_g, ive, nk);
            for (int i = 0; i < nk; ++i) ssvi_q.push_back({svi_w(fit.params, 0.0), k[i], w[i]});
        }
        const auto surf_rep = check_surface(Ts, slices, -1.5, 1.5, 601);
        std::printf("SVI surface: butterfly_ok=%d calendar_ok=%d min_g=%.4f max_calendar_violation=%.3e\n", surf_rep.butterfly_ok,
                    surf_rep.calendar_ok, surf_rep.min_g, surf_rep.max_calendar_violation);
        const SsviFit sf = ssvi_calibrate(ssvi_q);
        std::printf("SSVI fit: rho=%.4f eta=%.4f gamma=%.4f rmse(w)=%.3e, sufficient no-arb condition: %s\n", sf.params.rho,
                    sf.params.eta, sf.params.gamma, sf.rmse, ssvi_sufficient_no_arb(sf.params) ? "yes" : "no (not necessary)");
        const TotalVarianceSurface surf(Ts, slices);
        std::printf("Dupire local vol (sqrt of local variance) at k = -0.2, 0, 0.2:\n");
        for (int j = 0; j < nmat; ++j) {
            const double T = Ts[j];
            std::printf("  T=%.2f:", T);
            for (double k : {-0.2, 0.0, 0.2}) std::printf(" %.4f", std::sqrt(dupire_local_var(surf, k, T)));
            std::printf("\n");
            for (int i = 0; i < nk; ++i) {
                const double lv = dupire_local_var(surf, ks[j][i], T);
                csv.row({T, ks[j][i], ivs[j][i], std::sqrt(svi_w(slices[j], ks[j][i]) / T), svi_w(slices[j], ks[j][i]),
                         std::sqrt(lv)});
            }
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
